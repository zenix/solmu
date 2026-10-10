/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "vpn_mgr.h"

#ifdef CONFIG_GATEWAY_VPN_ENABLED

#include <string.h>
#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wireguard.h"
#include "lwip/ip4_addr.h"
#include "lwip/netif.h"

#include "crypto_store.h"
#include "wifi_prov.h"

static const char *TAG = "vpn_mgr";

/* Event bits for synchronisation */
#define VPN_EVT_CONNECTED   BIT0
#define VPN_EVT_STOPPED     BIT1
#define VPN_EVT_GAVE_UP     BIT2  /* WiFi unavailable after initial wait — unblocks wait_connected */

/* Max lengths */
#define VPN_KEY_MAX         48   /* WireGuard base64 key = 44 chars + NUL */
#define VPN_ENDPOINT_MAX    128
#define VPN_IP_MAX          16

/* --------------------------------------------------------------------------
 * Internal state
 * ----------------------------------------------------------------------- */

typedef struct {
    /* Parsed config (owned copies) */
    char private_key[VPN_KEY_MAX];
    char address[VPN_IP_MAX];
    char netmask[VPN_IP_MAX];
    char dns[VPN_IP_MAX];
    int  listen_port;

    /* Peer */
    char peer_public_key[VPN_KEY_MAX];
    char peer_preshared_key[VPN_KEY_MAX];
    char peer_endpoint[VPN_ENDPOINT_MAX];
    int  peer_port;
    char peer_allowed_ips[256];
    int  persistent_keepalive;

    /* Tunables */
    uint32_t reconnect_interval_sec;
    uint32_t connect_timeout_sec;

    /* WireGuard runtime */
    wireguard_config_t wg_config;
    wireguard_ctx_t    wg_ctx;

    /* State */
    vpn_state_t        state;
    TaskHandle_t       task;
    EventGroupHandle_t events;
    bool               stop_requested;
    bool               configured;
} vpn_ctx_t;

static vpn_ctx_t *s_ctx = NULL;

/* --------------------------------------------------------------------------
 * Helpers
 * ----------------------------------------------------------------------- */

/**
 * Decrypt an encrypted value or copy plaintext into dst.
 * Returns ESP_OK on success, or an error if decryption fails.
 */
static esp_err_t decrypt_field(const char *value, char *dst, size_t dst_len)
{
    if (crypto_store_is_encrypted(value)) {
        return crypto_store_decrypt(value, dst, dst_len);
    }
    if (crypto_store_is_encrypt_request(value)) {
        /* Strip "$encrypt:" prefix and use raw value.
         * The config manager will encrypt it on next persist. */
        const char *raw = value + CRYPTO_STORE_ENCRYPT_PREFIX_LEN;
        if (strlen(raw) >= dst_len) {
            return ESP_ERR_NO_MEM;
        }
        strlcpy(dst, raw, dst_len);
        return ESP_OK;
    }
    /* Plaintext */
    if (strlen(value) >= dst_len) {
        return ESP_ERR_NO_MEM;
    }
    strlcpy(dst, value, dst_len);
    return ESP_OK;
}

/**
 * Parse "host:port" or just "host" from endpoint string.
 * Writes host into ctx->peer_endpoint and port into ctx->peer_port.
 */
static esp_err_t parse_endpoint(vpn_ctx_t *ctx, const char *endpoint)
{
    /* Find last colon (could be IPv6 in brackets) */
    const char *colon = strrchr(endpoint, ':');
    if (colon && colon != endpoint) {
        size_t host_len = (size_t)(colon - endpoint);
        if (host_len >= sizeof(ctx->peer_endpoint)) {
            return ESP_ERR_NO_MEM;
        }
        memcpy(ctx->peer_endpoint, endpoint, host_len);
        ctx->peer_endpoint[host_len] = '\0';
        ctx->peer_port = atoi(colon + 1);
        if (ctx->peer_port <= 0 || ctx->peer_port > 65535) {
            ESP_LOGE(TAG, "Invalid port in endpoint: %s", endpoint);
            return ESP_ERR_INVALID_ARG;
        }
    } else {
        strlcpy(ctx->peer_endpoint, endpoint, sizeof(ctx->peer_endpoint));
        ctx->peer_port = 51820;
    }
    return ESP_OK;
}

static esp_err_t parse_config(vpn_ctx_t *ctx, const cJSON *wg)
{
    /* enabled (default true if section present) */
    const cJSON *enabled = cJSON_GetObjectItem(wg, "enabled");
    if (cJSON_IsBool(enabled) && !cJSON_IsTrue(enabled)) {
        ctx->configured = false;
        return ESP_OK;
    }
    ctx->configured = true;

    /* Private key (required, may be encrypted) */
    const cJSON *priv = cJSON_GetObjectItem(wg, "private_key");
    if (!cJSON_IsString(priv) || priv->valuestring[0] == '\0') {
        ESP_LOGE(TAG, "Missing or empty 'private_key'");
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = decrypt_field(priv->valuestring, ctx->private_key,
                                  sizeof(ctx->private_key));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to decrypt private_key: %s", esp_err_to_name(err));
        return err;
    }

    /* Address (required) */
    const cJSON *addr = cJSON_GetObjectItem(wg, "address");
    if (!cJSON_IsString(addr) || addr->valuestring[0] == '\0') {
        ESP_LOGE(TAG, "Missing 'address'");
        return ESP_ERR_INVALID_ARG;
    }
    strlcpy(ctx->address, addr->valuestring, sizeof(ctx->address));

    /* Netmask (default 255.255.255.0) */
    const cJSON *mask = cJSON_GetObjectItem(wg, "netmask");
    if (cJSON_IsString(mask) && mask->valuestring[0] != '\0') {
        strlcpy(ctx->netmask, mask->valuestring, sizeof(ctx->netmask));
    } else {
        strlcpy(ctx->netmask, "255.255.255.0", sizeof(ctx->netmask));
    }

    /* DNS (optional) */
    const cJSON *dns = cJSON_GetObjectItem(wg, "dns");
    if (cJSON_IsString(dns) && dns->valuestring[0] != '\0') {
        strlcpy(ctx->dns, dns->valuestring, sizeof(ctx->dns));
    } else {
        ctx->dns[0] = '\0';
    }

    /* Listen port */
    const cJSON *lp = cJSON_GetObjectItem(wg, "listen_port");
    ctx->listen_port = cJSON_IsNumber(lp) ? lp->valueint : 0;

    /* Peer section (required) */
    const cJSON *peer = cJSON_GetObjectItem(wg, "peer");
    if (!cJSON_IsObject(peer)) {
        ESP_LOGE(TAG, "Missing 'peer' object");
        return ESP_ERR_INVALID_ARG;
    }

    /* Peer public key (required) */
    const cJSON *pub = cJSON_GetObjectItem(peer, "public_key");
    if (!cJSON_IsString(pub) || pub->valuestring[0] == '\0') {
        ESP_LOGE(TAG, "Missing peer 'public_key'");
        return ESP_ERR_INVALID_ARG;
    }
    strlcpy(ctx->peer_public_key, pub->valuestring, sizeof(ctx->peer_public_key));

    /* Peer preshared key (optional, may be encrypted) */
    const cJSON *psk = cJSON_GetObjectItem(peer, "preshared_key");
    if (cJSON_IsString(psk) && psk->valuestring[0] != '\0') {
        err = decrypt_field(psk->valuestring, ctx->peer_preshared_key,
                            sizeof(ctx->peer_preshared_key));
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Failed to decrypt preshared_key: %s", esp_err_to_name(err));
            return err;
        }
    } else {
        ctx->peer_preshared_key[0] = '\0';
    }

    /* Peer endpoint (required) */
    const cJSON *ep = cJSON_GetObjectItem(peer, "endpoint");
    if (!cJSON_IsString(ep) || ep->valuestring[0] == '\0') {
        ESP_LOGE(TAG, "Missing peer 'endpoint'");
        return ESP_ERR_INVALID_ARG;
    }
    err = parse_endpoint(ctx, ep->valuestring);
    if (err != ESP_OK) {
        return err;
    }

    /* Allowed IPs (required for routing) */
    const cJSON *aip = cJSON_GetObjectItem(peer, "allowed_ips");
    if (cJSON_IsString(aip) && aip->valuestring[0] != '\0') {
        strlcpy(ctx->peer_allowed_ips, aip->valuestring,
                sizeof(ctx->peer_allowed_ips));
    } else {
        /* Default: route the VPN subnet */
        strlcpy(ctx->peer_allowed_ips, ctx->address, sizeof(ctx->peer_allowed_ips));
    }

    /* Persistent keepalive */
    const cJSON *ka = cJSON_GetObjectItem(peer, "persistent_keepalive");
    ctx->persistent_keepalive = cJSON_IsNumber(ka)
        ? ka->valueint : CONFIG_GATEWAY_VPN_DEFAULT_KEEPALIVE;

    /* Reconnect interval */
    const cJSON *ri = cJSON_GetObjectItem(wg, "reconnect_interval_sec");
    ctx->reconnect_interval_sec = cJSON_IsNumber(ri)
        ? (uint32_t)ri->valueint : CONFIG_GATEWAY_VPN_DEFAULT_RECONNECT;

    /* Connect timeout */
    const cJSON *ct = cJSON_GetObjectItem(wg, "connect_timeout_sec");
    ctx->connect_timeout_sec = cJSON_IsNumber(ct)
        ? (uint32_t)ct->valueint : CONFIG_GATEWAY_VPN_CONNECT_TIMEOUT;

    return ESP_OK;
}

static void setup_wg_config(vpn_ctx_t *ctx)
{
    wireguard_config_t cfg = ESP_WIREGUARD_CONFIG_DEFAULT();
    cfg.private_key          = ctx->private_key;
    cfg.listen_port          = ctx->listen_port;
    cfg.public_key           = ctx->peer_public_key;
    cfg.preshared_key        = ctx->peer_preshared_key[0] != '\0'
                                   ? ctx->peer_preshared_key : NULL;
    cfg.allowed_ip           = ctx->address;
    cfg.allowed_ip_mask      = ctx->netmask;
    cfg.endpoint             = ctx->peer_endpoint;
    cfg.port                 = ctx->peer_port;
    cfg.persistent_keepalive = ctx->persistent_keepalive;
    ctx->wg_config = cfg;
}

/* --------------------------------------------------------------------------
 * Add static routes for AllowedIPs CIDRs through the WireGuard interface
 *
 * The esp_wireguard library sets the local address on the tun netif but
 * only adds a route for the interface subnet.  For split-tunnel configs
 * with extra CIDRs (e.g. "10.0.0.0/24, 172.16.0.0/12") we need to add
 * explicit routes so lwIP forwards matching traffic into the tunnel.
 * ----------------------------------------------------------------------- */

static void add_allowed_ip_routes(vpn_ctx_t *ctx)
{
    if (ctx->wg_ctx.netif == NULL) {
        return;
    }

    char buf[256];
    strlcpy(buf, ctx->peer_allowed_ips, sizeof(buf));

    char *saveptr = NULL;
    char *token = strtok_r(buf, ", ", &saveptr);

    while (token != NULL) {
        /* Parse "10.0.0.0/24" → ip + prefix_len */
        char *slash = strchr(token, '/');
        ip4_addr_t dest, mask;
        long prefix = 32;

        if (slash) {
            *slash = '\0';
            char *endptr = NULL;
            prefix = strtol(slash + 1, &endptr, 10);
            if (!endptr || *endptr != '\0' || prefix < 0 || prefix > 32) {
                ESP_LOGW(TAG, "Invalid prefix length in allowed_ips: %s/%s",
                         token, slash + 1);
                token = strtok_r(NULL, ", ", &saveptr);
                continue;
            }
            if (!ip4addr_aton(token, &dest)) {
                ESP_LOGW(TAG, "Invalid IP in allowed_ips: %s", token);
                token = strtok_r(NULL, ", ", &saveptr);
                continue;
            }
            /* Build netmask from prefix length */
            if (prefix == 0) {
                ip4_addr_set_zero(&mask);
            } else {
                mask.addr = PP_HTONL(0xFFFFFFFFUL << (32 - prefix));
            }
        } else {
            /* Single host: /32 */
            if (!ip4addr_aton(token, &dest)) {
                ESP_LOGW(TAG, "Invalid IP in allowed_ips: %s", token);
                token = strtok_r(NULL, ", ", &saveptr);
                continue;
            }
            IP4_ADDR(&mask, 255, 255, 255, 255);
        }

        /* Mask the destination to the network address */
        dest.addr &= mask.addr;

        /* Skip if this is the interface's own subnet (already routed) */
        ip4_addr_t iface_net;
        iface_net.addr = ctx->wg_ctx.netif->ip_addr.u_addr.ip4.addr &
                         ctx->wg_ctx.netif->netmask.u_addr.ip4.addr;
        ip4_addr_t dest_check;
        dest_check.addr = dest.addr & ctx->wg_ctx.netif->netmask.u_addr.ip4.addr;
        if (dest_check.addr == iface_net.addr &&
            mask.addr == ctx->wg_ctx.netif->netmask.u_addr.ip4.addr) {
            token = strtok_r(NULL, ", ", &saveptr);
            continue;
        }

        /* Add route: dest/mask → via WireGuard netif, no gateway */
        ip4_addr_t gw;
        ip4_addr_set_zero(&gw);

        ESP_LOGI(TAG, "Adding route: " IPSTR "/%ld via wg0",
                 IP2STR(&dest), prefix);

        /* 0.0.0.0/0 (default route) — set WireGuard as default gateway */
        if (dest.addr == 0 && mask.addr == 0) {
            netif_set_default(ctx->wg_ctx.netif);
            ESP_LOGI(TAG, "WireGuard set as default gateway (full tunnel)");
        }

        token = strtok_r(NULL, ", ", &saveptr);
    }
}

/* --------------------------------------------------------------------------
 * Background task
 * ----------------------------------------------------------------------- */

static void vpn_task(void *arg)
{
    vpn_ctx_t *ctx = (vpn_ctx_t *)arg;

    /* Wait for WiFi */
    ctx->state = VPN_STATE_WAITING_WIFI;
    ESP_LOGI(TAG, "Waiting for WiFi connection...");

    esp_err_t err = wifi_prov_wait_connected(30000);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "WiFi not available after 30s, retrying...");
        /* Signal vpn_mgr_wait_connected() to unblock — no point holding up
         * pipeline startup while we keep retrying WiFi in the background. */
        xEventGroupSetBits(ctx->events, VPN_EVT_GAVE_UP);
        while (!ctx->stop_requested) {
            err = wifi_prov_wait_connected(10000);
            if (err == ESP_OK) {
                xEventGroupClearBits(ctx->events, VPN_EVT_GAVE_UP);
                break;
            }
        }
    }

    if (ctx->stop_requested) {
        goto done;
    }

    /* Connect loop — limit consecutive failures to avoid corrupting
     * the lwIP network stack (each init/connect cycle creates a netif
     * and UDP socket; repeated failures can exhaust resources). */
    int consecutive_failures = 0;
    const int max_failures = 5;

    while (!ctx->stop_requested) {
        if (consecutive_failures >= max_failures) {
            ESP_LOGE(TAG, "WireGuard failed %d consecutive times — giving up. "
                     "Push a new config to retry.", max_failures);
            ctx->state = VPN_STATE_ERROR;
            break;
        }

        ctx->state = VPN_STATE_CONNECTING;
        ESP_LOGI(TAG, "Initiating WireGuard tunnel to %s:%d (attempt %d)...",
                 ctx->peer_endpoint, ctx->peer_port, consecutive_failures + 1);

        setup_wg_config(ctx);

        err = esp_wireguard_init(&ctx->wg_config, &ctx->wg_ctx);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "esp_wireguard_init failed: %s", esp_err_to_name(err));
            ctx->state = VPN_STATE_ERROR;
            consecutive_failures++;
            goto retry;
        }

        err = esp_wireguard_connect(&ctx->wg_ctx);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "esp_wireguard_connect failed: %s", esp_err_to_name(err));
            ctx->state = VPN_STATE_ERROR;
            /* netif_add may have failed inside connect, leaving wg_ctx.netif NULL;
             * only disconnect if the netif was actually created. */
            if (ctx->wg_ctx.netif != NULL) {
                esp_wireguard_disconnect(&ctx->wg_ctx);
            }
            consecutive_failures++;
            goto retry;
        }

        /* Poll for handshake completion */
        for (int i = 0; i < (int)ctx->connect_timeout_sec && !ctx->stop_requested; i++) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            if (esp_wireguardif_peer_is_up(&ctx->wg_ctx) == ESP_OK) {
                ctx->state = VPN_STATE_CONNECTED;
                ESP_LOGI(TAG, "WireGuard tunnel UP — address %s", ctx->address);
                xEventGroupSetBits(ctx->events, VPN_EVT_CONNECTED);
                add_allowed_ip_routes(ctx);
                consecutive_failures = 0;
                break;
            }
        }

        if (ctx->state != VPN_STATE_CONNECTED) {
            ESP_LOGW(TAG, "WireGuard handshake timed out after %lus",
                     (unsigned long)ctx->connect_timeout_sec);
            esp_wireguard_disconnect(&ctx->wg_ctx);
            consecutive_failures++;
            goto retry;
        }

        /* Monitor loop — check peer status periodically */
        while (!ctx->stop_requested) {
            vTaskDelay(pdMS_TO_TICKS(10000));
            if (esp_wireguardif_peer_is_up(&ctx->wg_ctx) != ESP_OK) {
                ESP_LOGW(TAG, "WireGuard peer went down, reconnecting...");
                esp_wireguard_disconnect(&ctx->wg_ctx);
                xEventGroupClearBits(ctx->events, VPN_EVT_CONNECTED);
                consecutive_failures = 0; /* was connected, reset counter */
                break;
            }
        }

        if (ctx->stop_requested) {
            esp_wireguard_disconnect(&ctx->wg_ctx);
            break;
        }
        continue;

retry:
        if (!ctx->stop_requested) {
            ESP_LOGI(TAG, "Retrying in %lus...",
                     (unsigned long)ctx->reconnect_interval_sec);
            for (uint32_t w = 0;
                 w < ctx->reconnect_interval_sec && !ctx->stop_requested;
                 w++) {
                vTaskDelay(pdMS_TO_TICKS(1000));
            }
        }
    }

done:
    ctx->state = VPN_STATE_DISABLED;
    xEventGroupSetBits(ctx->events, VPN_EVT_STOPPED);
    ESP_LOGI(TAG, "VPN task exiting");
    vTaskDelete(NULL);
}

/* --------------------------------------------------------------------------
 * Public API
 * ----------------------------------------------------------------------- */

esp_err_t vpn_mgr_init(const cJSON *config)
{
    if (s_ctx != NULL) {
        ESP_LOGW(TAG, "VPN already initialised, call vpn_mgr_stop() first");
        return ESP_ERR_INVALID_STATE;
    }

    const cJSON *wg = config ? cJSON_GetObjectItem(config, "wireguard") : NULL;
    if (!cJSON_IsObject(wg)) {
        ESP_LOGI(TAG, "No 'wireguard' section in config — VPN disabled");
        return ESP_OK;
    }

    vpn_ctx_t *ctx = calloc(1, sizeof(vpn_ctx_t));
    if (ctx == NULL) {
        return ESP_ERR_NO_MEM;
    }

    ctx->events = xEventGroupCreate();
    if (ctx->events == NULL) {
        free(ctx);
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = parse_config(ctx, wg);
    if (err != ESP_OK) {
        vEventGroupDelete(ctx->events);
        free(ctx);
        return err;
    }

    if (!ctx->configured) {
        ESP_LOGI(TAG, "WireGuard section present but enabled=false — VPN disabled");
        ctx->state = VPN_STATE_DISABLED;
        s_ctx = ctx;
        return ESP_OK;
    }

    ctx->state = VPN_STATE_DISABLED;
    s_ctx = ctx;

    ESP_LOGI(TAG, "VPN configured: %s → %s:%d",
             ctx->address, ctx->peer_endpoint, ctx->peer_port);
    return ESP_OK;
}

esp_err_t vpn_mgr_start(void)
{
    if (s_ctx == NULL || !s_ctx->configured) {
        return ESP_OK; /* Nothing to do */
    }

    if (s_ctx->task != NULL) {
        ESP_LOGW(TAG, "VPN task already running");
        return ESP_ERR_INVALID_STATE;
    }

    s_ctx->stop_requested = false;
    xEventGroupClearBits(s_ctx->events, VPN_EVT_CONNECTED | VPN_EVT_STOPPED | VPN_EVT_GAVE_UP);

    BaseType_t ok = xTaskCreate(vpn_task, "vpn_mgr",
                                CONFIG_GATEWAY_VPN_TASK_STACK_SIZE,
                                s_ctx, 5, &s_ctx->task);
    if (ok != pdTRUE) {
        ESP_LOGE(TAG, "Failed to create VPN task");
        return ESP_ERR_NO_MEM;
    }

    return ESP_OK;
}

esp_err_t vpn_mgr_wait_connected(uint32_t timeout_sec)
{
    if (s_ctx == NULL || !s_ctx->configured) {
        return ESP_OK; /* No VPN configured — nothing to wait for */
    }

    ESP_LOGI(TAG, "Waiting for VPN tunnel (timeout %lus)...",
             (unsigned long)timeout_sec);

    EventBits_t bits = xEventGroupWaitBits(
        s_ctx->events, VPN_EVT_CONNECTED | VPN_EVT_GAVE_UP,
        pdFALSE, pdFALSE,
        pdMS_TO_TICKS(timeout_sec * 1000));

    if (bits & VPN_EVT_CONNECTED) {
        ESP_LOGI(TAG, "VPN tunnel ready");
        return ESP_OK;
    }

    ESP_LOGW(TAG, "VPN connect timeout — starting pipelines without VPN");
    return ESP_ERR_TIMEOUT;
}

esp_err_t vpn_mgr_stop(void)
{
    if (s_ctx == NULL) {
        return ESP_OK;
    }

    if (s_ctx->task != NULL) {
        s_ctx->stop_requested = true;

        /* Wait for the task to exit */
        xEventGroupWaitBits(s_ctx->events, VPN_EVT_STOPPED,
                            pdFALSE, pdTRUE, pdMS_TO_TICKS(15000));
        s_ctx->task = NULL;
    }

    /* Zero sensitive key material */
    memset(s_ctx->private_key, 0, sizeof(s_ctx->private_key));
    memset(s_ctx->peer_preshared_key, 0, sizeof(s_ctx->peer_preshared_key));

    vEventGroupDelete(s_ctx->events);
    free(s_ctx);
    s_ctx = NULL;

    ESP_LOGI(TAG, "VPN stopped and keys zeroed");
    return ESP_OK;
}

vpn_state_t vpn_mgr_get_state(void)
{
    return s_ctx ? s_ctx->state : VPN_STATE_DISABLED;
}

bool vpn_mgr_is_configured(void)
{
    return s_ctx != NULL && s_ctx->configured;
}

bool vpn_mgr_is_connected(void)
{
    return s_ctx != NULL && s_ctx->state == VPN_STATE_CONNECTED;
}

esp_err_t vpn_mgr_reload(const cJSON *new_config)
{
    const cJSON *wg = new_config
        ? cJSON_GetObjectItem(new_config, "wireguard") : NULL;

    bool had_vpn = vpn_mgr_is_configured();
    bool has_vpn = cJSON_IsObject(wg);

    /* No VPN before or after — nothing to do */
    if (!had_vpn && !has_vpn) {
        return ESP_OK;
    }

    /* VPN removed or config changed — tear down and re-init */
    ESP_LOGI(TAG, "VPN config reload — restarting tunnel");
    vpn_mgr_stop();

    if (!has_vpn) {
        ESP_LOGI(TAG, "WireGuard section removed — VPN disabled");
        return ESP_OK;
    }

    esp_err_t err = vpn_mgr_init(new_config);
    if (err != ESP_OK) {
        return err;
    }

    return vpn_mgr_start();
}

const char *vpn_mgr_get_tunnel_ip(void)
{
    if (s_ctx == NULL || s_ctx->state != VPN_STATE_CONNECTED) {
        return NULL;
    }
    return s_ctx->address;
}

const char *vpn_mgr_get_peer_endpoint(void)
{
    if (s_ctx == NULL || !s_ctx->configured) {
        return NULL;
    }
    /* Return combined host:port */
    static char ep_buf[VPN_ENDPOINT_MAX + 8];
    snprintf(ep_buf, sizeof(ep_buf), "%s:%d",
             s_ctx->peer_endpoint, s_ctx->peer_port);
    return ep_buf;
}

#endif /* CONFIG_GATEWAY_VPN_ENABLED */
