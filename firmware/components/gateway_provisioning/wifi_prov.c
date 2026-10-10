/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "wifi_prov.h"
#include "crypto_store.h"
#include "security_mgr.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include <string.h>

#ifndef CONFIG_ESP_WIFI_SSID
#define CONFIG_ESP_WIFI_SSID ""
#endif
#ifndef CONFIG_ESP_WIFI_PASSWORD
#define CONFIG_ESP_WIFI_PASSWORD ""
#endif

static const char *TAG = "wifi_prov";

#define WIFI_CONNECTED_BIT  BIT0
#define WIFI_FAIL_BIT       BIT1
#define MAX_RETRY           10

#define NVS_NAMESPACE       "wifi"
#define NVS_KEY_SSID        "ssid"
#define NVS_KEY_PASSWORD    "password"
#define NVS_KEY_LOCKED      "locked"
#define NVS_KEY_HMAC        "hmac"
#define NVS_KEY_NONCE       "nonce"

#define WIFI_HMAC_LEN       32
#define WIFI_NONCE_LEN      32

static EventGroupHandle_t s_wifi_events;
static int s_retry_count;
static volatile bool s_connected;

volatile uint8_t g_wifi_prov_bod_state = WIFI_PROV_BOD_NONE;

static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        g_wifi_prov_bod_state = WIFI_PROV_BOD_STARTED;
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_CONNECTED) {
        g_wifi_prov_bod_state = WIFI_PROV_BOD_CONNECTED;
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_retry_count < MAX_RETRY) {
            esp_wifi_connect();
            s_retry_count++;
            ESP_LOGI(TAG, "Retrying connection (%d/%d)", s_retry_count, MAX_RETRY);
        } else {
            xEventGroupSetBits(s_wifi_events, WIFI_FAIL_BIT);
            ESP_LOGW(TAG, "Max retries reached — Wi-Fi connection failed");
        }
        s_connected = false;
        g_wifi_prov_bod_state = WIFI_PROV_BOD_DISCONNECTED;
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        ESP_LOGI(TAG, "Connected! IP: " IPSTR, IP2STR(&event->ip_info.ip));
        /* Machine-parseable sentinel for system test scripts (grep 'ip:[0-9.]+') */
        ESP_LOGI(TAG, "ip:" IPSTR, IP2STR(&event->ip_info.ip));
        s_retry_count = 0;
        s_connected = true;
        g_wifi_prov_bod_state = WIFI_PROV_BOD_GOT_IP;
        xEventGroupSetBits(s_wifi_events, WIFI_CONNECTED_BIT);
    }
}

/* Try to load credentials from NVS.  Returns true if found. */
static bool load_nvs_credentials(char *ssid, size_t ssid_len,
                                 char *password, size_t pass_len)
{
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) {
        return false;
    }

    size_t len = ssid_len;
    esp_err_t err = nvs_get_str(nvs, NVS_KEY_SSID, ssid, &len);
    if (err != ESP_OK || len == 0) {
        nvs_close(nvs);
        return false;
    }

    /* Read password — may be encrypted */
    char enc_buf[256] = {0};
    len = sizeof(enc_buf);
    err = nvs_get_str(nvs, NVS_KEY_PASSWORD, enc_buf, &len);
    nvs_close(nvs);

    if (err != ESP_OK) {
        password[0] = '\0';
        return true; /* SSID found, open network */
    }

    /* Decrypt if encrypted, otherwise use plaintext */
    if (crypto_store_is_encrypted(enc_buf)) {
        err = crypto_store_decrypt(enc_buf, password, pass_len);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Failed to decrypt WiFi password: %s", esp_err_to_name(err));
            password[0] = '\0';
            return true;
        }
    } else {
        strncpy(password, enc_buf, pass_len - 1);
        password[pass_len - 1] = '\0';
    }

    return true;
}

/*
 * Verify NVS WiFi credentials against stored HMAC.
 * Returns true if credentials are trusted (HMAC valid, or verification skipped).
 * Returns false if HMAC mismatch — caller should refuse to connect.
 */
static bool verify_nvs_wifi_hmac(const char *ssid, const char *password)
{
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) {
        return true; /* No NVS — nothing to verify */
    }

    uint8_t stored_nonce[WIFI_NONCE_LEN];
    uint8_t stored_hmac[WIFI_HMAC_LEN];
    size_t nonce_len = sizeof(stored_nonce);
    size_t hmac_len = sizeof(stored_hmac);

    esp_err_t err_nonce = nvs_get_blob(nvs, NVS_KEY_NONCE, stored_nonce, &nonce_len);
    esp_err_t err_hmac  = nvs_get_blob(nvs, NVS_KEY_HMAC, stored_hmac, &hmac_len);
    nvs_close(nvs);

    /* If nonce/hmac keys are missing, skip verification (backwards compat) */
    if (err_nonce != ESP_OK || err_hmac != ESP_OK) {
        return true;
    }

    if (nonce_len != WIFI_NONCE_LEN || hmac_len != WIFI_HMAC_LEN) {
        ESP_LOGW(TAG, "WiFi HMAC/nonce unexpected size — skipping verification");
        return true;
    }

    if (!security_mgr_is_available()) {
        ESP_LOGW(TAG, "ATECC unavailable — skipping WiFi HMAC verification");
        return true;
    }

    /* Build data = nonce || ssid || password */
    size_t ssid_len = strlen(ssid);
    size_t pass_len = strlen(password);
    size_t data_len = WIFI_NONCE_LEN + ssid_len + pass_len;
    uint8_t *data = malloc(data_len);
    if (!data) {
        ESP_LOGE(TAG, "OOM in WiFi HMAC verification");
        return false;
    }
    memcpy(data, stored_nonce, WIFI_NONCE_LEN);
    memcpy(data + WIFI_NONCE_LEN, ssid, ssid_len);
    memcpy(data + WIFI_NONCE_LEN + ssid_len, password, pass_len);

    esp_err_t err = security_mgr_hmac_verify(ATECC_SLOT_FUTURE_AUTH,
                                              data, data_len, stored_hmac);
    free(data);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "WiFi HMAC verification FAILED — refusing to connect");
        ESP_LOGW(TAG, "NVS credentials may have been tampered with");
        return false;
    }

    ESP_LOGI(TAG, "WiFi HMAC verification passed");
    return true;
}

esp_err_t wifi_prov_init(void)
{
    g_wifi_prov_bod_state = WIFI_PROV_BOD_INIT;

    s_wifi_events = xEventGroupCreate();
    if (!s_wifi_events) return ESP_ERR_NO_MEM;

    ESP_ERROR_CHECK(esp_netif_init());
    esp_netif_create_default_wifi_sta();

    ESP_ERROR_CHECK(esp_event_handler_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL));

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));

    /* Credential priority: NVS > compile-time > none */
    char ssid[33] = {0};
    char password[65] = {0};
    const char *source = NULL;

    if (load_nvs_credentials(ssid, sizeof(ssid), password, sizeof(password))) {
        if (!verify_nvs_wifi_hmac(ssid, password)) {
            wifi_prov_clear_credentials();
            memset(ssid, 0, sizeof(ssid));
            memset(password, 0, sizeof(password));
            /* Fall through to compile-time or disconnected */
        } else {
            source = "NVS";
        }
    }
    if (!source && strlen(CONFIG_ESP_WIFI_SSID) > 0) {
        strncpy(ssid, CONFIG_ESP_WIFI_SSID, sizeof(ssid) - 1);
        strncpy(password, CONFIG_ESP_WIFI_PASSWORD, sizeof(password) - 1);
        source = "compile-time";
    }

    if (ssid[0] == '\0') {
        ESP_LOGI(TAG, "No WiFi credentials configured — staying disconnected");
        ESP_ERROR_CHECK(esp_wifi_start());
        /* Cap Wi-Fi peak current during TX burst — reduces brownout risk on
         * current-limited supplies.  68 = 17 dBm (default is 80 = 20 dBm). */
        esp_wifi_set_max_tx_power(68);
        return ESP_OK;
    }

    wifi_config_t wifi_config = {
        .sta = {
            .threshold.authmode = (password[0] != '\0')
                                  ? WIFI_AUTH_WPA2_PSK
                                  : WIFI_AUTH_OPEN,
        },
    };
    strlcpy((char *)wifi_config.sta.ssid, ssid, sizeof(wifi_config.sta.ssid));
    strlcpy((char *)wifi_config.sta.password, password, sizeof(wifi_config.sta.password));

    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());
    /* Cap Wi-Fi peak current during TX burst — reduces brownout risk on
     * current-limited supplies.  68 = 17 dBm (default is 80 = 20 dBm). */
    esp_wifi_set_max_tx_power(68);

    ESP_LOGI(TAG, "Connecting to SSID: %s (source: %s)", ssid, source);

    /* Clear sensitive data from stack */
    memset(password, 0, sizeof(password));
    memset(wifi_config.sta.password, 0, sizeof(wifi_config.sta.password));
    return ESP_OK;
}

bool wifi_prov_is_provisioned(void)
{
    return s_connected;
}

esp_err_t wifi_prov_reset(void)
{
    ESP_LOGI(TAG, "Disconnecting Wi-Fi");
    return esp_wifi_disconnect();
}

esp_err_t wifi_prov_wait_connected(uint32_t timeout_ms)
{
    EventBits_t bits = xEventGroupWaitBits(s_wifi_events,
                                           WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
                                           pdFALSE, pdFALSE,
                                           pdMS_TO_TICKS(timeout_ms));

    if (bits & WIFI_CONNECTED_BIT) {
        return ESP_OK;
    }
    return ESP_ERR_TIMEOUT;
}

esp_err_t wifi_prov_set_credentials(const char *ssid, const char *password)
{
    if (!ssid || ssid[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;

    err = nvs_set_str(nvs, NVS_KEY_SSID, ssid);
    if (err != ESP_OK) {
        nvs_close(nvs);
        return err;
    }

    /* Encrypt password if crypto_store is available */
    const char *pw = password ? password : "";
    if (crypto_store_is_available() && strlen(pw) > 0) {
        size_t enc_buf_len = CRYPTO_STORE_MAX_ENC_LEN(strlen(pw));
        char *enc_buf = malloc(enc_buf_len);
        if (!enc_buf) {
            nvs_close(nvs);
            return ESP_ERR_NO_MEM;
        }
        size_t out_len = 0;
        err = crypto_store_encrypt(pw, enc_buf, enc_buf_len, &out_len);
        if (err == ESP_OK) {
            err = nvs_set_str(nvs, NVS_KEY_PASSWORD, enc_buf);
        } else {
            ESP_LOGW(TAG, "Encryption failed (%s) — storing plaintext", esp_err_to_name(err));
            err = nvs_set_str(nvs, NVS_KEY_PASSWORD, pw);
        }
        free(enc_buf);
    } else {
        if (!crypto_store_is_available() && strlen(pw) > 0) {
            ESP_LOGW(TAG, "ATECC unavailable — storing WiFi password in plaintext");
        }
        err = nvs_set_str(nvs, NVS_KEY_PASSWORD, pw);
    }

    if (err != ESP_OK) {
        nvs_close(nvs);
        return err;
    }

    /* Clear stale HMAC/nonce from prior provisioning (e.g. NVS injection).
     * The new credentials don't match the old HMAC, so keeping them would
     * cause boot-time verify_nvs_wifi_hmac() to wipe the credentials. */
    nvs_erase_key(nvs, NVS_KEY_HMAC);
    nvs_erase_key(nvs, NVS_KEY_NONCE);

    /* Mark as locked */
    err = nvs_set_u8(nvs, NVS_KEY_LOCKED, 1);
    if (err != ESP_OK) {
        nvs_close(nvs);
        return err;
    }

    err = nvs_commit(nvs);
    nvs_close(nvs);

    ESP_LOGI(TAG, "WiFi credentials stored for SSID: %s (locked)", ssid);
    return err;
}

esp_err_t wifi_prov_get_ssid(char *ssid_buf, size_t buf_len)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs);
    if (err != ESP_OK) return ESP_ERR_NOT_FOUND;

    size_t len = buf_len;
    err = nvs_get_str(nvs, NVS_KEY_SSID, ssid_buf, &len);
    nvs_close(nvs);

    if (err != ESP_OK || len == 0) {
        return ESP_ERR_NOT_FOUND;
    }
    return ESP_OK;
}

esp_err_t wifi_prov_clear_credentials(void)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;

    nvs_erase_key(nvs, NVS_KEY_SSID);
    nvs_erase_key(nvs, NVS_KEY_PASSWORD);
    nvs_erase_key(nvs, NVS_KEY_HMAC);
    nvs_erase_key(nvs, NVS_KEY_NONCE);
    nvs_set_u8(nvs, NVS_KEY_LOCKED, 0);

    err = nvs_commit(nvs);
    nvs_close(nvs);

    ESP_LOGI(TAG, "WiFi credentials cleared (unlocked)");
    return err;
}

bool wifi_prov_is_locked(void)
{
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) {
        return false;
    }

    uint8_t locked = 0;
    nvs_get_u8(nvs, NVS_KEY_LOCKED, &locked);
    nvs_close(nvs);

    return locked == 1;
}
