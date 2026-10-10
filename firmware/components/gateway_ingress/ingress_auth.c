/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ingress_auth.h"
#include "security_mgr.h"
#include "esp_log.h"
#include "mbedtls/constant_time.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "ingress_auth";

/* Constant-time comparison using mbedTLS (hardened against timing attacks) */
static bool ct_compare(const uint8_t *a, const uint8_t *b, size_t len)
{
    return mbedtls_ct_memcmp(a, b, len) == 0;
}

static ingress_auth_method_t parse_method(const char *str)
{
    if (!str) return INGRESS_AUTH_NONE;
    if (strcmp(str, "psk") == 0)      return INGRESS_AUTH_PSK;
    if (strcmp(str, "token") == 0)    return INGRESS_AUTH_TOKEN;
    if (strcmp(str, "cert") == 0)     return INGRESS_AUTH_CERT;
    if (strcmp(str, "userpass") == 0) return INGRESS_AUTH_USERPASS;
    return INGRESS_AUTH_NONE;
}

esp_err_t ingress_auth_load(ingress_auth_store_t *store, const cJSON *auth_obj)
{
    memset(store, 0, sizeof(*store));

    if (!auth_obj || !cJSON_IsObject(auth_obj)) {
        store->enabled = false;
        return ESP_OK;
    }

    const cJSON *entry_json;
    cJSON_ArrayForEach(entry_json, auth_obj) {
        if (store->count >= INGRESS_AUTH_MAX) {
            ESP_LOGW(TAG, "Ingress auth store full, ignoring remaining entries");
            break;
        }

        const char *dev_id = entry_json->string;
        if (!dev_id || !dev_id[0]) continue;

        ingress_auth_entry_t *e = &store->entries[store->count];
        strlcpy(e->device_id, dev_id, sizeof(e->device_id));

        if (cJSON_IsObject(entry_json)) {
            const cJSON *method = cJSON_GetObjectItem(entry_json, "method");
            e->method = parse_method(
                cJSON_IsString(method) ? method->valuestring : NULL);

            const cJSON *psk_hex = cJSON_GetObjectItem(entry_json, "psk_hex");
            const cJSON *psk     = cJSON_GetObjectItem(entry_json, "psk");
            const cJSON *token   = cJSON_GetObjectItem(entry_json, "token");

            if (cJSON_IsString(psk_hex)) {
                /* Hex-decode: "a3b2f1..." -> raw bytes */
                const char *hex = psk_hex->valuestring;
                size_t hex_len = strlen(hex);
                size_t bin_len = hex_len / 2;
                if (bin_len > sizeof(e->secret))
                    bin_len = sizeof(e->secret);
                for (size_t i = 0; i < bin_len; i++) {
                    unsigned int byte_val;
                    if (sscanf(hex + i * 2, "%02x", &byte_val) == 1)
                        e->secret[i] = (uint8_t)byte_val;
                }
                e->secret_len = (uint8_t)bin_len;
                ESP_LOGI(TAG, "Device '%s' PSK loaded from hex (%u bytes)",
                         e->device_id, (unsigned)bin_len);
            } else if (cJSON_IsString(psk)) {
                size_t len = strlen(psk->valuestring);
                if (len > sizeof(e->secret)) len = sizeof(e->secret);
                memcpy(e->secret, psk->valuestring, len);
                e->secret_len = (uint8_t)len;
            } else if (cJSON_IsString(token)) {
                size_t len = strlen(token->valuestring);
                if (len > sizeof(e->secret)) len = sizeof(e->secret);
                memcpy(e->secret, token->valuestring, len);
                e->secret_len = (uint8_t)len;
            }

            /* ATECC slot for hardware HMAC (-1 = software PSK) */
            e->atecc_slot = -1;
            const cJSON *slot = cJSON_GetObjectItem(entry_json, "atecc_slot");
            if (cJSON_IsNumber(slot)) {
                int s = slot->valueint;
                if (s == ATECC_SLOT_PSK_HMAC_0 || s == ATECC_SLOT_PSK_HMAC_1) {
                    e->atecc_slot = (int8_t)s;
                    ESP_LOGI(TAG, "Device '%s' using ATECC slot %d",
                             e->device_id, s);
                } else {
                    ESP_LOGW(TAG, "Device '%s' invalid atecc_slot %d (use %d or %d)",
                             e->device_id, s,
                             ATECC_SLOT_PSK_HMAC_0, ATECC_SLOT_PSK_HMAC_1);
                }
            }

            /* Username/password for INGRESS_AUTH_USERPASS (MQTT broker credentials) */
            if (e->method == INGRESS_AUTH_USERPASS) {
                const cJSON *user = cJSON_GetObjectItem(entry_json, "username");
                if (cJSON_IsString(user))
                    strlcpy(e->username, user->valuestring, sizeof(e->username));
                const cJSON *pass = cJSON_GetObjectItem(entry_json, "password");
                if (cJSON_IsString(pass))
                    strlcpy(e->password, pass->valuestring, sizeof(e->password));
                ESP_LOGI(TAG, "Device '%s' userpass credentials loaded (user='%s')",
                         e->device_id, e->username);
            }
        }

        ESP_LOGI(TAG, "Auth entry '%s' method=%d", e->device_id, e->method);
        store->count++;
    }

    store->enabled = (store->count > 0);
    ESP_LOGI(TAG, "Loaded %d auth entries (enabled=%d)", store->count, store->enabled);
    return ESP_OK;
}

const ingress_auth_entry_t *ingress_auth_find(const ingress_auth_store_t *store,
                                               const char *device_id)
{
    if (!store || !device_id) return NULL;

    for (int i = 0; i < store->count; i++) {
        if (strcmp(store->entries[i].device_id, device_id) == 0) {
            return &store->entries[i];
        }
    }
    return NULL;
}

esp_err_t ingress_auth_authenticate(const ingress_auth_store_t *store,
                                     const char *device_id,
                                     const uint8_t *credential,
                                     size_t cred_len)
{
    if (!store || !store->enabled) return ESP_OK;

    const ingress_auth_entry_t *e = ingress_auth_find(store, device_id);
    if (!e) return ESP_ERR_NOT_FOUND;

    switch (e->method) {
        case INGRESS_AUTH_NONE:
            return ESP_OK;

        case INGRESS_AUTH_TOKEN:
            if (cred_len != e->secret_len) {
                return ESP_ERR_INVALID_STATE;
            }
            if (!ct_compare(credential, e->secret, cred_len)) {
                return ESP_ERR_INVALID_STATE;
            }
            return ESP_OK;

        case INGRESS_AUTH_PSK:
            if (e->atecc_slot >= 0) {
                /* Hardware HMAC: use specified ATECC slot */
                if (!security_mgr_is_available()) {
                    ESP_LOGE(TAG, "ATECC slot %d required for '%s' but chip unavailable",
                             e->atecc_slot, device_id);
                    return ESP_ERR_INVALID_STATE;
                }
                uint8_t hmac_cred[32];
                uint8_t hmac_stored[32];
                esp_err_t e1 = security_mgr_hmac_sha256(
                    e->atecc_slot, credential, cred_len, hmac_cred);
                esp_err_t e2 = security_mgr_hmac_sha256(
                    e->atecc_slot, e->secret, e->secret_len, hmac_stored);
                if (e1 == ESP_OK && e2 == ESP_OK) {
                    return ct_compare(hmac_cred, hmac_stored, 32)
                        ? ESP_OK : ESP_ERR_INVALID_STATE;
                }
                ESP_LOGE(TAG, "ATECC HMAC op failed for '%s' slot %d",
                         device_id, e->atecc_slot);
                return ESP_ERR_INVALID_STATE;
            }
            /* Software path: direct constant-time compare */
            if (cred_len != e->secret_len) {
                return ESP_ERR_INVALID_STATE;
            }
            if (!ct_compare(credential, e->secret, cred_len)) {
                return ESP_ERR_INVALID_STATE;
            }
            return ESP_OK;

        case INGRESS_AUTH_CERT:
            /* Certificate CN matching handled at TLS layer */
            return ESP_OK;

        case INGRESS_AUTH_USERPASS: {
            size_t pass_len = strlen(e->password);
            if (cred_len != pass_len) {
                return ESP_ERR_INVALID_STATE;
            }
            if (!ct_compare(credential, (const uint8_t *)e->password, cred_len)) {
                return ESP_ERR_INVALID_STATE;
            }
            return ESP_OK;
        }

        default:
            return ESP_ERR_NOT_SUPPORTED;
    }
}

esp_err_t ingress_auth_authenticate_cert(const ingress_auth_store_t *store,
                                          const char *device_id,
                                          const char *cert_cn)
{
    if (!store || !device_id || !cert_cn) return ESP_ERR_INVALID_ARG;

    const ingress_auth_entry_t *e = ingress_auth_find(store, device_id);
    if (!e) return ESP_ERR_NOT_FOUND;

    if (e->method != INGRESS_AUTH_CERT) {
        ESP_LOGW(TAG, "Device '%s' not configured for cert auth", device_id);
        return ESP_ERR_NOT_SUPPORTED;
    }

    if (strcmp(device_id, cert_cn) != 0) {
        ESP_LOGW(TAG, "Cert CN '%s' does not match device '%s'", cert_cn, device_id);
        return ESP_ERR_INVALID_STATE;
    }

    return ESP_OK;
}
