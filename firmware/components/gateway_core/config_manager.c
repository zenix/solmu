/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "config_manager.h"
#include <stdbool.h>
#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <string.h>
#include <stdlib.h>

#include "crypto_store.h"

static const char *TAG = "cfg_mgr";

static cJSON            *s_merged_config;
static SemaphoreHandle_t s_mutex;
static bool              s_initialized;

static const char *s_factory_defaults =
    "{"
      "\"devices\":["
        "{"
          "\"id\":\"temp_01\","
          "\"label\":\"Temperature sensor 1\","
          "\"auth\":{\"method\":\"none\"},"
          "\"tags\":{\"unit\":\"celsius\",\"zone\":\"warehouse\"}"
        "},"
        "{"
          "\"id\":\"temp_02\","
          "\"label\":\"Temperature sensor 2\","
          "\"auth\":{\"method\":\"psk\",\"psk\":\"secret123\"},"
          "\"tags\":{\"unit\":\"celsius\",\"zone\":\"office\"}"
        "}"
      "],"
      "\"pipelines\":["
        "{"
          "\"id\":\"demo\","
          "\"exec\":\"dedicated\","
          "\"ingress\":{"
            "\"type\":\"mqtt_listen\","
            "\"config\":{\"port\":1883}"
          "},"
          "\"stages\":["
            "{"
              "\"type\":\"filter\","
              "\"name\":\"range_check\","
              "\"config\":{\"field\":\"value\",\"min\":-9999,\"max\":9999}"
            "}"
          "],"
          "\"egress\":["
            "{"
              "\"type\":\"mqtt_pub\","
              "\"config\":{"
                "\"broker\":\"mqtt://127.0.0.1:1883\","
                "\"topic\":\"gw/demo/out\","
                "\"qos\":0"
              "}"
            "}"
          "]"
        "}"
      "]"
    "}";

const char *config_factory_defaults_json(void)
{
    return s_factory_defaults;
}

/* ---------- NVS chunked read/write ---------- */

static esp_err_t nvs_write_chunked(const char *ns, const char *json_str)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(ns, NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;

    size_t total_len = strlen(json_str);
    uint8_t chunk_idx = 0;
    size_t offset = 0;

    while (offset < total_len) {
        size_t chunk_len = total_len - offset;
        if (chunk_len > CFG_NVS_CHUNK_SIZE) {
            chunk_len = CFG_NVS_CHUNK_SIZE;
        }

        char key[16];
        snprintf(key, sizeof(key), "%s%u", CFG_NVS_KEY_PREFIX, (unsigned)chunk_idx);

        err = nvs_set_blob(handle, key, json_str + offset, chunk_len);
        if (err != ESP_OK) {
            nvs_close(handle);
            return err;
        }

        offset += chunk_len;
        chunk_idx++;
        if (chunk_idx == 0) {   /* uint8_t overflow at 256 chunks */
            ESP_LOGE(TAG, "Config too large to store in NVS (>%d chunks)",
                     255);
            nvs_close(handle);
            return ESP_ERR_NO_MEM;
        }
    }

    char count_key[16];
    snprintf(count_key, sizeof(count_key), "%s_n", CFG_NVS_KEY_PREFIX);
    err = nvs_set_u8(handle, count_key, (uint8_t)chunk_idx);
    if (err != ESP_OK) {
        nvs_close(handle);
        return err;
    }

    err = nvs_commit(handle);
    nvs_close(handle);
    return err;
}

static char *nvs_read_chunked(const char *ns)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(ns, NVS_READONLY, &handle);
    if (err != ESP_OK) return NULL;

    char count_key[16];
    snprintf(count_key, sizeof(count_key), "%s_n", CFG_NVS_KEY_PREFIX);

    uint8_t num_chunks = 0;
    err = nvs_get_u8(handle, count_key, &num_chunks);
    if (err != ESP_OK || num_chunks == 0) {
        nvs_close(handle);
        return NULL;
    }

    /* First pass: calculate total size */
    size_t total_len = 0;
    for (uint8_t i = 0; i < num_chunks; i++) {
        char key[16];
        snprintf(key, sizeof(key), "%s%u", CFG_NVS_KEY_PREFIX, (unsigned)i);
        size_t chunk_len = 0;
        err = nvs_get_blob(handle, key, NULL, &chunk_len);
        if (err != ESP_OK) {
            nvs_close(handle);
            return NULL;
        }
        total_len += chunk_len;
    }

    char *buf = malloc(total_len + 1);
    if (!buf) {
        nvs_close(handle);
        return NULL;
    }

    /* Second pass: read chunks */
    size_t offset = 0;
    for (uint8_t i = 0; i < num_chunks; i++) {
        char key[16];
        snprintf(key, sizeof(key), "%s%u", CFG_NVS_KEY_PREFIX, (unsigned)i);
        size_t chunk_len = total_len - offset;
        err = nvs_get_blob(handle, key, buf + offset, &chunk_len);
        if (err != ESP_OK) {
            free(buf);
            nvs_close(handle);
            return NULL;
        }
        offset += chunk_len;
    }

    buf[total_len] = '\0';
    nvs_close(handle);
    return buf;
}

/* ---------- Crypto tree walkers ---------- */

/**
 * Walk the cJSON tree and encrypt any string value starting with "$encrypt:".
 * The remainder after the prefix is the plaintext to encrypt.  On success the
 * node's value is replaced with "$enc:vN:base64..." in-place.
 */
static void config_encrypt_pending(cJSON *node)
{
    if (!node) return;

    if (cJSON_IsString(node) && node->valuestring) {
        if (crypto_store_is_encrypt_request(node->valuestring)) {
            const char *plaintext = node->valuestring +
                                    CRYPTO_STORE_ENCRYPT_PREFIX_LEN;
            size_t pt_len = strlen(plaintext);
            size_t buf_len = CRYPTO_STORE_MAX_ENC_LEN(pt_len);
            char *enc_buf = malloc(buf_len);
            if (enc_buf) {
                size_t out_len = 0;
                esp_err_t err = crypto_store_encrypt(plaintext, enc_buf,
                                                     buf_len, &out_len);
                if (err == ESP_OK) {
                    cJSON_SetValuestring(node, enc_buf);
                    ESP_LOGD(TAG, "Encrypted pending credential (%u → %u bytes)",
                             (unsigned)pt_len, (unsigned)out_len);
                } else {
                    ESP_LOGE(TAG, "Failed to encrypt credential: %s",
                             esp_err_to_name(err));
                }
                free(enc_buf);
            } else {
                ESP_LOGE(TAG, "OOM allocating encrypt buffer (%u bytes)",
                         (unsigned)buf_len);
            }
        }
    }

    /* Recurse into objects and arrays */
    cJSON *child = node->child;
    while (child) {
        config_encrypt_pending(child);
        child = child->next;
    }
}

/**
 * Walk the cJSON tree and decrypt any string value starting with
 * "$enc:v1:" or "$enc:v2:".  Replaces the value in-place with the plaintext.
 */
static void config_decrypt_all(cJSON *node)
{
    if (!node) return;

    if (cJSON_IsString(node) && node->valuestring) {
        if (crypto_store_is_encrypted(node->valuestring)) {
            /* strlen(enc_token) is always a safe upper bound for plaintext */
            size_t buf_len = strlen(node->valuestring) + 1;
            char *pt_buf = malloc(buf_len);
            if (pt_buf) {
                esp_err_t err = crypto_store_decrypt(node->valuestring,
                                                     pt_buf, buf_len);
                if (err == ESP_OK) {
                    cJSON_SetValuestring(node, pt_buf);
                } else {
                    ESP_LOGE(TAG, "Failed to decrypt credential: %s",
                             esp_err_to_name(err));
                }
                free(pt_buf);
            }
        }
    }

    /* Recurse into objects and arrays */
    cJSON *child = node->child;
    while (child) {
        config_decrypt_all(child);
        child = child->next;
    }
}

/* ---------- JSON depth guard ---------- */

#define CFG_JSON_MAX_DEPTH 20

/**
 * Quick pre-scan: reject JSON with nesting beyond max_depth to prevent
 * stack exhaustion inside the recursive cJSON parser.
 */
static bool json_depth_ok(const char *str, int max_depth)
{
    int depth = 0;
    for (const char *p = str; *p; p++) {
        if (*p == '{' || *p == '[') {
            if (++depth > max_depth) return false;
        } else if (*p == '}' || *p == ']') {
            depth--;
        }
    }
    return true;
}

/* ---------- JSON deep merge: overlay wins ---------- */

static void json_deep_merge(cJSON *base, const cJSON *overlay)
{
    const cJSON *item;
    cJSON_ArrayForEach(item, overlay) {
        cJSON *existing = cJSON_GetObjectItem(base, item->string);
        if (existing && cJSON_IsObject(existing) && cJSON_IsObject(item)) {
            json_deep_merge(existing, item);
        } else {
            cJSON_DeleteItemFromObject(base, item->string);
            cJSON_AddItemToObject(base, item->string, cJSON_Duplicate(item, true));
        }
    }
}

static cJSON *build_merged_config(bool decrypt)
{
    /* Layer 1: factory defaults */
    cJSON *merged = cJSON_Parse(s_factory_defaults);
    if (!merged) {
        ESP_LOGE(TAG, "Failed to parse factory defaults");
        return NULL;
    }

    /* Inject compile-time OTA broker if configured and not already present */
#ifdef CONFIG_IOTGW_OTA_BROKER_URI
    {
        const char *ota_uri = CONFIG_IOTGW_OTA_BROKER_URI;
        if (ota_uri[0] != '\0' && !cJSON_HasObjectItem(merged, "ota_broker")) {
            cJSON_AddStringToObject(merged, "ota_broker", ota_uri);
        }
    }
#endif

    /* Layer 2: user config from NVS */
    char *user_json = nvs_read_chunked(CFG_NVS_NAMESPACE_USER);
    if (user_json) {
        if (!json_depth_ok(user_json, CFG_JSON_MAX_DEPTH)) {
            ESP_LOGE(TAG, "User config JSON exceeds max depth %d", CFG_JSON_MAX_DEPTH);
            free(user_json);
            user_json = NULL;
        }
    }
    if (user_json) {
        cJSON *user = cJSON_Parse(user_json);
        if (user) {
            json_deep_merge(merged, user);
            cJSON_Delete(user);
            ESP_LOGI(TAG, "User config merged (%d bytes)", (int)strlen(user_json));
        } else {
            ESP_LOGW(TAG, "Failed to parse user config JSON");
        }
        free(user_json);
    }

    /* Layer 3: OTA override from NVS */
    char *ota_json = nvs_read_chunked(CFG_NVS_NAMESPACE_OTA);
    if (ota_json) {
        if (!json_depth_ok(ota_json, CFG_JSON_MAX_DEPTH)) {
            ESP_LOGE(TAG, "OTA config JSON exceeds max depth %d", CFG_JSON_MAX_DEPTH);
            free(ota_json);
            ota_json = NULL;
        }
    }
    if (ota_json) {
        cJSON *ota = cJSON_Parse(ota_json);
        if (ota) {
            json_deep_merge(merged, ota);
            cJSON_Delete(ota);
            ESP_LOGI(TAG, "OTA config merged (%d bytes)", (int)strlen(ota_json));
        } else {
            ESP_LOGW(TAG, "Failed to parse OTA config JSON");
        }
        free(ota_json);
    }

    /* Decrypt encrypted credentials for runtime use */
    if (decrypt && crypto_store_is_available()) {
        config_decrypt_all(merged);
    }

    return merged;
}

/* ---------- Boot-time NVS encryption ---------- */

/**
 * Scan an NVS namespace for "$encrypt:" prefixed values (written externally,
 * e.g. by a provisioning script or test harness) and encrypt them in-place
 * before the merged config tree is built.  This ensures that even values
 * that bypass config_manager_set_user/set_ota are encrypted at rest.
 */
static void encrypt_pending_in_nvs(const char *ns)
{
    if (!crypto_store_is_available()) return;

    char *json = nvs_read_chunked(ns);
    if (!json) return;

    cJSON *tree = cJSON_Parse(json);
    free(json);
    if (!tree) return;

    /* Check if any $encrypt: values exist before doing work */
    char *before = cJSON_PrintUnformatted(tree);
    config_encrypt_pending(tree);
    char *after = cJSON_PrintUnformatted(tree);

    if (before && after && strcmp(before, after) != 0) {
        /* Something changed — write back */
        esp_err_t err = nvs_write_chunked(ns, after);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "Encrypted pending credentials in NVS '%s' (%s format)",
                     ns,
                     crypto_store_get_mode() == CRYPTO_MODE_HW_AES
                         ? CRYPTO_STORE_ENC_V2_PREFIX
                         : CRYPTO_STORE_ENC_V1B_PREFIX);
        } else {
            ESP_LOGE(TAG, "Failed to write encrypted NVS '%s': %s",
                     ns, esp_err_to_name(err));
        }
    }

    cJSON_free(before);
    cJSON_free(after);
    cJSON_Delete(tree);
}

/* ---------- Public API ---------- */

esp_err_t config_manager_init(void)
{
    if (s_initialized) return ESP_OK;

    s_mutex = xSemaphoreCreateMutex();
    if (!s_mutex) return ESP_ERR_NO_MEM;

    /* Encrypt any "$encrypt:" values pre-populated in NVS before building
     * the merged config.  This handles values written externally (e.g. by
     * provisioning tools or test harnesses) that never pass through
     * config_manager_set_user/set_ota. */
    encrypt_pending_in_nvs(CFG_NVS_NAMESPACE_USER);
    encrypt_pending_in_nvs(CFG_NVS_NAMESPACE_OTA);

    s_merged_config = build_merged_config(true);
    if (!s_merged_config) {
        return ESP_FAIL;
    }

    s_initialized = true;
    ESP_LOGI(TAG, "Config manager initialized");
    return ESP_OK;
}

cJSON *config_manager_get(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    cJSON *copy = s_merged_config ? cJSON_Duplicate(s_merged_config, true) : NULL;
    xSemaphoreGive(s_mutex);
    return copy;
}

/**
 * Parse JSON, encrypt any "$encrypt:" values, serialise back and write to NVS.
 * Returns ESP_OK on success, or ESP_ERR_* on failure.
 */
static esp_err_t encrypt_and_write(const char *ns, const char *json_str,
                                   const char *label)
{
    cJSON *tree = cJSON_Parse(json_str);
    if (!tree) {
        ESP_LOGE(TAG, "Invalid JSON for %s config", label);
        return ESP_ERR_INVALID_ARG;
    }

    /* Encrypt "$encrypt:" values before persisting to NVS */
    if (crypto_store_is_available()) {
        config_encrypt_pending(tree);
    }

    char *serialised = cJSON_PrintUnformatted(tree);
    cJSON_Delete(tree);
    if (!serialised) {
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = nvs_write_chunked(ns, serialised);
    cJSON_free(serialised);
    return err;
}

esp_err_t config_manager_set_user(const char *json_str)
{
    if (!json_str) return ESP_ERR_INVALID_ARG;
    return encrypt_and_write(CFG_NVS_NAMESPACE_USER, json_str, "user");
}

esp_err_t config_manager_set_ota(const char *json_str)
{
    if (!json_str) return ESP_ERR_INVALID_ARG;
    return encrypt_and_write(CFG_NVS_NAMESPACE_OTA, json_str, "OTA");
}

esp_err_t config_manager_reload(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);

    cJSON *new_config = build_merged_config(true);
    if (!new_config) {
        xSemaphoreGive(s_mutex);
        ESP_LOGE(TAG, "Config reload failed — keeping previous config");
        return ESP_FAIL;
    }

    if (s_merged_config) {
        cJSON_Delete(s_merged_config);
    }
    s_merged_config = new_config;

    xSemaphoreGive(s_mutex);
    ESP_LOGI(TAG, "Config reloaded");
    return ESP_OK;
}

void config_manager_dump(void)
{
    if (!s_merged_config) {
        ESP_LOGI(TAG, "No config loaded");
        return;
    }
    char *str = cJSON_Print(s_merged_config);
    if (str) {
        ESP_LOGI(TAG, "Current config:\n%s", str);
        cJSON_free(str);
    }
}

cJSON *config_manager_get_display_json(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    cJSON *display = build_merged_config(false);
    xSemaphoreGive(s_mutex);
    return display;
}
