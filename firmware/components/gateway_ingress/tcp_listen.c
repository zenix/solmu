/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "module_registry.h"
#include "message.h"
#include "device_registry.h"
#include "ingress_auth.h"
#include "dead_letter.h"
#include "security_mgr.h"
#include "tls_helper.h"
#include "esp_log.h"
#include "esp_tls.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "cJSON.h"
#include "mbedtls/sha256.h"
#include "mbedtls/constant_time.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "tcp_listen";

typedef struct {
    uint16_t      port;
    ingress_auth_store_t auth_store;
    bool          use_tls;
    QueueHandle_t out_queue;
    TaskHandle_t  task;
    int           listen_sock;
    bool          running;
    /* TLS server cert — loaded from ATECC608C in start(), freed on stop */
    char         *server_cert_pem;
    size_t        server_cert_len;
} tcp_listen_ctx_t;

/* ------------------------------------------------------------------ */
/* I/O abstraction: raw socket vs esp_tls                              */
/* ------------------------------------------------------------------ */

typedef struct {
    int         sock;
    esp_tls_t  *tls;    /* NULL for raw socket mode */
} tcp_conn_t;

static int tcp_conn_recv(tcp_conn_t *conn, void *buf, int len)
{
    if (conn->tls) {
        return esp_tls_conn_read(conn->tls, buf, (size_t)len);
    }
    return recv(conn->sock, buf, (size_t)len, 0);
}

static void tcp_conn_close(tcp_conn_t *conn)
{
    if (conn->tls) {
        esp_tls_server_session_delete(conn->tls);
        conn->tls = NULL;
    }
    if (conn->sock >= 0) {
        close(conn->sock);
        conn->sock = -1;
    }
}

static void tcp_accept_task(void *arg)
{
    tcp_listen_ctx_t *c = (tcp_listen_ctx_t *)arg;

    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port = htons(c->port),
        .sin_addr.s_addr = INADDR_ANY,
    };

    c->listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (c->listen_sock < 0) {
        ESP_LOGE(TAG, "Failed to create socket");
        vTaskDelete(NULL);
        return;
    }

    int opt = 1;
    setsockopt(c->listen_sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    if (bind(c->listen_sock, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        ESP_LOGE(TAG, "Bind failed on port %u", c->port);
        close(c->listen_sock);
        vTaskDelete(NULL);
        return;
    }

    if (listen(c->listen_sock, 1) != 0) {
        close(c->listen_sock);
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "Listening on TCP%s port %u", c->use_tls ? "+TLS" : "", c->port);

    /* Prepare TLS server config if enabled */
    esp_tls_cfg_server_t tls_cfg = {0};
    if (c->use_tls && c->server_cert_pem) {
        tls_cfg.servercert_buf  = (const uint8_t *)c->server_cert_pem;
        tls_cfg.servercert_bytes = c->server_cert_len;
    }

    while (c->running) {
        struct sockaddr_in client_addr;
        socklen_t addr_len = sizeof(client_addr);
        int client_sock = accept(c->listen_sock, (struct sockaddr *)&client_addr, &addr_len);
        if (client_sock < 0) continue;

        ESP_LOGI(TAG, "TCP client connected");

        tcp_conn_t conn = { .sock = client_sock, .tls = NULL };

        /* Wrap with TLS if configured */
        if (c->use_tls) {
            conn.tls = esp_tls_init();
            if (!conn.tls ||
                esp_tls_server_session_create(&tls_cfg, client_sock, conn.tls) != ESP_OK) {
                ESP_LOGW(TAG, "TLS handshake failed");
                if (conn.tls) esp_tls_server_session_delete(conn.tls);
                close(client_sock);
                continue;
            }
            ESP_LOGI(TAG, "TLS session established");
        }

        /*
         * Auth frame: first recv is expected to be JSON.
         * Production: {"id":"xxx","ts":"epoch","sig":"HMAC-SHA256(psk,ts)"}
         * Legacy:     {"id":"xxx","token":"cleartext_psk"}
         * Subsequent frames are data.
         */
        char auth_buf[128] = {0};
        char device_id[32] = {0};
        bool authenticated = !c->auth_store.enabled;

        if (c->auth_store.enabled) {
            int n = tcp_conn_recv(&conn, auth_buf, sizeof(auth_buf) - 1);
            if (n > 0) {
                auth_buf[n] = '\0';
                cJSON *auth = cJSON_Parse(auth_buf);
                if (auth) {
                    const cJSON *id  = cJSON_GetObjectItem(auth, "id");
                    const cJSON *sig = cJSON_GetObjectItem(auth, "sig");
                    const cJSON *ts  = cJSON_GetObjectItem(auth, "ts");
                    const cJSON *token = cJSON_GetObjectItem(auth, "token");

                    if (cJSON_IsString(id) && cJSON_IsString(sig) && cJSON_IsString(ts)) {
                        /*
                         * HMAC-signed auth frame (production):
                         *   {"id":"xxx", "ts":"epoch", "sig":"hex(HMAC-SHA256(psk, ts))"}
                         */
                        const ingress_auth_entry_t *entry =
                            ingress_auth_find(&c->auth_store, id->valuestring);
                        if (entry) {
                            const char *ts_str = ts->valuestring;
                            size_t ts_len = strlen(ts_str);
                            uint8_t expected_hmac[32];
                            bool hmac_ok = false;

                            /* Per-entry routing: ATECC slot or software */
                            if (entry->atecc_slot >= 0) {
                                if (!security_mgr_is_available()) {
                                    ESP_LOGE(TAG, "ATECC slot %d required for '%s' but unavailable",
                                             entry->atecc_slot, id->valuestring);
                                } else {
                                    esp_err_t e = security_mgr_hmac_sha256(
                                        entry->atecc_slot,
                                        (const uint8_t *)ts_str, ts_len,
                                        expected_hmac);
                                    if (e == ESP_OK) hmac_ok = true;
                                }
                            }

                            /* Software HMAC path */
                            if (!hmac_ok && entry->atecc_slot < 0) {
                                uint8_t key_padded[64] = {0};
                                size_t klen = entry->secret_len;
                                if (klen > 64) klen = 64;
                                memcpy(key_padded, entry->secret, klen);

                                uint8_t ipad[64], opad[64];
                                for (int i = 0; i < 64; i++) {
                                    ipad[i] = key_padded[i] ^ 0x36;
                                    opad[i] = key_padded[i] ^ 0x5C;
                                }
                                uint8_t inner[32];
                                mbedtls_sha256_context sha_ctx;
                                mbedtls_sha256_init(&sha_ctx);
                                mbedtls_sha256_starts(&sha_ctx, 0);
                                mbedtls_sha256_update(&sha_ctx, ipad, 64);
                                mbedtls_sha256_update(&sha_ctx, (const uint8_t *)ts_str, ts_len);
                                mbedtls_sha256_finish(&sha_ctx, inner);
                                mbedtls_sha256_free(&sha_ctx);

                                mbedtls_sha256_init(&sha_ctx);
                                mbedtls_sha256_starts(&sha_ctx, 0);
                                mbedtls_sha256_update(&sha_ctx, opad, 64);
                                mbedtls_sha256_update(&sha_ctx, inner, 32);
                                mbedtls_sha256_finish(&sha_ctx, expected_hmac);
                                mbedtls_sha256_free(&sha_ctx);
                                hmac_ok = true;
                            }

                            if (hmac_ok) {
                                /* Convert expected HMAC to hex and compare */
                                char expected_hex[65];
                                for (int i = 0; i < 32; i++)
                                    snprintf(expected_hex + i * 2, 3, "%02x", expected_hmac[i]);

                                const char *sig_str = sig->valuestring;
                                if (strlen(sig_str) == 64 &&
                                    mbedtls_ct_memcmp(sig_str, expected_hex, 64) == 0) {
                                    if (msg_device_id_valid(id->valuestring)) {
                                        strlcpy(device_id, id->valuestring, sizeof(device_id));
                                        authenticated = true;
                                        device_registry_update_seen(device_id);
                                        ESP_LOGI(TAG, "HMAC-signed TCP auth OK for '%s'", device_id);
                                    }
                                }
                            }
                        }
                    } else if (cJSON_IsString(id) && cJSON_IsString(token)) {
                        /* Legacy cleartext token auth */
                        esp_err_t err = ingress_auth_authenticate(
                            &c->auth_store, id->valuestring,
                            (const uint8_t *)token->valuestring,
                            strlen(token->valuestring));
                        if (err == ESP_OK && msg_device_id_valid(id->valuestring)) {
                            strlcpy(device_id, id->valuestring, sizeof(device_id));
                            authenticated = true;
                            device_registry_update_seen(device_id);
                        }
                    }
                    cJSON_Delete(auth);
                }
            }

            if (!authenticated) {
                ESP_LOGW(TAG, "TCP auth failed");
                tcp_conn_close(&conn);
                continue;
            }
        }

        while (c->running) {
            message_envelope_t *msg = msg_pool_alloc(1);
            if (!msg) { vTaskDelay(pdMS_TO_TICKS(100)); continue; }

            int n = tcp_conn_recv(&conn, (char *)msg->payload, MSG_PAYLOAD_MAX);
            if (n <= 0) {
                msg_pool_free(msg);
                break;
            }

            msg->payload_len = (uint16_t)n;
            strlcpy(msg->source_id, "tcp_listen", sizeof(msg->source_id));
            strlcpy(msg->device_id, device_id, sizeof(msg->device_id));
            if (authenticated) {
                msg->device_flags = DEV_FLAG_AUTHENTICATED | DEV_FLAG_KNOWN_DEVICE;
            }
            snprintf(msg->topic, sizeof(msg->topic), "tcp/%s", device_id);

            if (xQueueSend(c->out_queue, &msg, pdMS_TO_TICKS(100)) != pdTRUE) {
                msg_pool_free(msg);
            }
        }

        tcp_conn_close(&conn);
        ESP_LOGI(TAG, "TCP client disconnected");
    }

    close(c->listen_sock);
    vTaskDelete(NULL);
}

static esp_err_t tcp_listen_init(const cJSON *config, void **ctx)
{
    tcp_listen_ctx_t *c = calloc(1, sizeof(tcp_listen_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *j;
    j = cJSON_GetObjectItem(config, "port");
    c->port = cJSON_IsNumber(j) ? (uint16_t)j->valueint : 9000;

    ingress_auth_load(&c->auth_store, cJSON_GetObjectItem(config, "auth"));

    j = cJSON_GetObjectItem(config, "tls");
    c->use_tls = cJSON_IsTrue(j);

    ESP_LOGI(TAG, "tcp_listen: port=%u auth=%d tls=%d",
             c->port, c->auth_store.enabled, c->use_tls);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t tcp_listen_start(void *ctx, QueueHandle_t out_queue)
{
    tcp_listen_ctx_t *c = (tcp_listen_ctx_t *)ctx;
    c->out_queue = out_queue;
    c->running = true;

    /* Load server certificate from ATECC608C for TLS mode */
    if (c->use_tls && security_mgr_is_available()) {
        c->server_cert_pem = malloc(TLS_HELPER_PEM_CERT_MAX);
        if (c->server_cert_pem) {
            size_t pem_len = 0;
            if (tls_helper_get_device_cert_pem(c->server_cert_pem,
                                                TLS_HELPER_PEM_CERT_MAX,
                                                &pem_len) == ESP_OK) {
                c->server_cert_len = pem_len;
                ESP_LOGI(TAG, "TLS server cert loaded (%u bytes)", (unsigned)pem_len);
            } else {
                free(c->server_cert_pem);
                c->server_cert_pem = NULL;
                ESP_LOGW(TAG, "Failed to load ATECC cert for TLS");
            }
        }
    }

    BaseType_t ret = xTaskCreate(tcp_accept_task, "tcp_listen",
                                  4096, c, 3, &c->task);
    return (ret == pdPASS) ? ESP_OK : ESP_FAIL;
}

static void tcp_listen_stop(void *ctx)
{
    tcp_listen_ctx_t *c = (tcp_listen_ctx_t *)ctx;
    if (c) {
        c->running = false;
        if (c->listen_sock >= 0) close(c->listen_sock);
        vTaskDelay(pdMS_TO_TICKS(200));
        free(c->server_cert_pem);
        free(c);
    }
}

const module_descriptor_t tcp_listen_descriptor = {
    .name  = "tcp_listen",
    .type  = MODULE_INGRESS,
    .init  = tcp_listen_init,
    .start = tcp_listen_start,
    .stop  = tcp_listen_stop,
};
