/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "http_auth_helper.h"
#include "ingress_auth.h"
#include "device_registry.h"
#include "message.h"
#include "security_mgr.h"
#include "esp_log.h"
#include "mbedtls/base64.h"
#include "mbedtls/sha256.h"
#include "mbedtls/constant_time.h"
#include "mbedtls/platform_util.h"
#include <string.h>
#include <stdlib.h>
#include <time.h>

/* Maximum allowed age of X-Device-Timestamp (seconds) to prevent replay */
#define HMAC_TIMESTAMP_MAX_AGE_S  60

static const char *TAG = "http_auth";

esp_err_t http_auth_authenticate(httpd_req_t *req,
                                 const ingress_auth_store_t *auth_store,
                                 http_auth_result_t *out)
{
    memset(out, 0, sizeof(*out));

    char auth_hdr[128] = {0};
    char dev_id[32]    = {0};
    char token_buf[64] = {0};

    /* --- Try Authorization header first --- */
    if (httpd_req_get_hdr_value_str(req, "Authorization",
                                    auth_hdr, sizeof(auth_hdr)) == ESP_OK) {

        if (strncmp(auth_hdr, "Bearer ", 7) == 0) {
            /* Bearer token — need X-Device-Id to know which device */
            const char *token = auth_hdr + 7;
            size_t token_len  = strlen(token);

            if (httpd_req_get_hdr_value_str(req, "X-Device-Id",
                                            dev_id, sizeof(dev_id)) != ESP_OK) {
                ESP_LOGW(TAG, "Bearer token without X-Device-Id");
                return ESP_ERR_INVALID_ARG;
            }

            if (!msg_device_id_valid(dev_id)) {
                ESP_LOGW(TAG, "Invalid device_id in X-Device-Id header");
                return ESP_ERR_INVALID_ARG;
            }
            strlcpy(out->device_id, dev_id, sizeof(out->device_id));
            esp_err_t err = ingress_auth_authenticate(
                auth_store, dev_id, (const uint8_t *)token, token_len);
            if (err == ESP_OK) {
                out->device_flags = DEV_FLAG_AUTHENTICATED | DEV_FLAG_KNOWN_DEVICE;
                device_registry_update_seen(dev_id);
            }
            return err;

        } else if (strncmp(auth_hdr, "Basic ", 6) == 0) {
            /* Basic auth: base64(device_id:secret) */
            const char *b64 = auth_hdr + 6;
            uint8_t decoded[96] = {0};
            size_t  decoded_len = 0;

            if (mbedtls_base64_decode(decoded, sizeof(decoded) - 1,
                                      &decoded_len,
                                      (const uint8_t *)b64,
                                      strlen(b64)) != 0) {
                ESP_LOGW(TAG, "Malformed Basic auth base64");
                return ESP_ERR_INVALID_ARG;
            }
            decoded[decoded_len] = '\0';

            char *colon = strchr((char *)decoded, ':');
            if (!colon) {
                ESP_LOGW(TAG, "Basic auth missing ':' separator");
                return ESP_ERR_INVALID_ARG;
            }
            *colon = '\0';
            const char *id     = (const char *)decoded;
            const char *secret = colon + 1;
            size_t secret_len  = decoded_len - (size_t)(secret - (const char *)decoded);

            if (!msg_device_id_valid(id)) {
                ESP_LOGW(TAG, "Invalid device_id in Basic auth");
                return ESP_ERR_INVALID_ARG;
            }
            strlcpy(out->device_id, id, sizeof(out->device_id));
            esp_err_t err = ingress_auth_authenticate(
                auth_store, id, (const uint8_t *)secret, secret_len);
            if (err == ESP_OK) {
                out->device_flags = DEV_FLAG_AUTHENTICATED | DEV_FLAG_KNOWN_DEVICE;
                device_registry_update_seen(id);
            }
            return err;
        }
        /* Unknown Authorization scheme — fall through to header-based */
    }

    /* --- Try X-Device-Id + X-Device-Token headers --- */
    if (httpd_req_get_hdr_value_str(req, "X-Device-Id",
                                    dev_id, sizeof(dev_id)) == ESP_OK) {
        if (!msg_device_id_valid(dev_id)) {
            ESP_LOGW(TAG, "Invalid device_id in X-Device-Id header");
            return ESP_ERR_INVALID_ARG;
        }
        strlcpy(out->device_id, dev_id, sizeof(out->device_id));

        if (httpd_req_get_hdr_value_str(req, "X-Device-Token",
                                        token_buf, sizeof(token_buf)) == ESP_OK) {
            /* Have both ID and credential — full authenticate */
            esp_err_t err = ingress_auth_authenticate(
                auth_store, dev_id, (const uint8_t *)token_buf, strlen(token_buf));
            if (err == ESP_OK) {
                out->device_flags = DEV_FLAG_AUTHENTICATED | DEV_FLAG_KNOWN_DEVICE;
                device_registry_update_seen(dev_id);
            }
            return err;
        }

        /*
         * HMAC-signed request: X-Device-Signature + X-Device-Timestamp
         * Signature = hex(HMAC-SHA256(psk, timestamp + uri))
         * Prevents replay attacks (timestamp must be recent) and doesn't
         * expose the PSK on the wire.
         */
        char sig_hex[65] = {0};
        char timestamp[20] = {0};
        if (httpd_req_get_hdr_value_str(req, "X-Device-Signature",
                                        sig_hex, sizeof(sig_hex)) == ESP_OK &&
            httpd_req_get_hdr_value_str(req, "X-Device-Timestamp",
                                        timestamp, sizeof(timestamp)) == ESP_OK) {

            const ingress_auth_entry_t *entry = ingress_auth_find(auth_store, dev_id);
            if (!entry) return ESP_ERR_NOT_FOUND;

            /* Validate timestamp freshness to prevent replay attacks.
             * Uses wall-clock time (requires SNTP sync).  If the system
             * clock hasn't been set yet (pre-2020), skip the check rather
             * than rejecting every request before NTP is available. */
            long ts_epoch = strtol(timestamp, NULL, 10);
            time_t now_epoch;
            time(&now_epoch);
            if (ts_epoch > 0 && now_epoch > 1577836800L) { /* 2020-01-01 */
                long age = (long)now_epoch - ts_epoch;
                if (age < 0) age = -age;
                if (age > HMAC_TIMESTAMP_MAX_AGE_S) {
                    ESP_LOGW(TAG, "HMAC timestamp too old/future for '%s' (age=%lds)",
                             dev_id, age);
                    return ESP_ERR_INVALID_STATE;
                }
            }

            /* Build the signing input: timestamp + request URI */
            char sign_input[128];
            int sign_len = snprintf(sign_input, sizeof(sign_input), "%s%s",
                                    timestamp, req->uri);
            if (sign_len < 0 || sign_len >= (int)sizeof(sign_input)) {
                return ESP_ERR_INVALID_ARG;
            }

            /* Compute HMAC-SHA256(psk, sign_input) */
            uint8_t expected_hmac[32];
            bool hmac_ok = false;

            if (entry->atecc_slot >= 0) {
                if (!security_mgr_is_available()) {
                    ESP_LOGE(TAG, "ATECC slot %d required for '%s' but unavailable",
                             entry->atecc_slot, dev_id);
                    return ESP_ERR_INVALID_STATE;
                }
                esp_err_t hmac_err = security_mgr_hmac_sha256(
                    entry->atecc_slot,
                    (const uint8_t *)sign_input, (size_t)sign_len,
                    expected_hmac);
                if (hmac_err == ESP_OK) hmac_ok = true;
            }

            if (!hmac_ok) {
                /* Software HMAC-SHA256 using the stored PSK */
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
                mbedtls_sha256_update(&sha_ctx, (const uint8_t *)sign_input,
                                      (size_t)sign_len);
                mbedtls_sha256_finish(&sha_ctx, inner);
                mbedtls_sha256_free(&sha_ctx);

                mbedtls_sha256_init(&sha_ctx);
                mbedtls_sha256_starts(&sha_ctx, 0);
                mbedtls_sha256_update(&sha_ctx, opad, 64);
                mbedtls_sha256_update(&sha_ctx, inner, 32);
                mbedtls_sha256_finish(&sha_ctx, expected_hmac);
                mbedtls_sha256_free(&sha_ctx);
            }

            /* Convert expected HMAC to hex for comparison */
            char expected_hex[65];
            for (int i = 0; i < 32; i++) {
                snprintf(expected_hex + i * 2, 3, "%02x", expected_hmac[i]);
            }

            /* Constant-time compare of hex strings */
            if (mbedtls_ct_memcmp(sig_hex, expected_hex, 64) == 0) {
                out->device_flags = DEV_FLAG_AUTHENTICATED | DEV_FLAG_KNOWN_DEVICE;
                device_registry_update_seen(dev_id);
                return ESP_OK;
            }
            ESP_LOGW(TAG, "HMAC signature mismatch for device '%s'", dev_id);
            return ESP_ERR_INVALID_STATE;
        }

    }

    /* No identifying headers at all */
    return ESP_ERR_NOT_FOUND;
}
