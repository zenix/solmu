/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ota_config.h"
#include "config_manager.h"
#include "pipeline_router.h"
#include "vpn_mgr.h"
#include "security_mgr.h"
#include "esp_log.h"
#include "esp_random.h"
#include "mqtt_client.h"
#include "nvs.h"
#include "cJSON.h"
#include <string.h>
#include <stdlib.h>

static const char *TAG = "ota_cfg";

/* NVS monotonic version counter */
#define OTA_VER_NVS_NAMESPACE  "ota_ver"
#define OTA_VER_CFG_KEY        "cfg"

static esp_mqtt_client_handle_t s_client;

/* Reassembly buffer for fragmented MQTT messages */
static char  *s_reassembly_buf;
static size_t s_reassembly_off;

/* Hex string to bytes */
static int hex_to_bytes(const char *hex, uint8_t *out, size_t out_len)
{
    size_t hex_len = strlen(hex);
    if (hex_len / 2 > out_len) return -1;

    for (size_t i = 0; i < hex_len / 2; i++) {
        unsigned int byte;
        if (sscanf(&hex[i * 2], "%2x", &byte) != 1) return -1;
        out[i] = (uint8_t)byte;
    }
    return (int)(hex_len / 2);
}

static uint32_t read_stored_config_version(void)
{
    nvs_handle_t h;
    uint32_t ver = 0;
    if (nvs_open(OTA_VER_NVS_NAMESPACE, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u32(h, OTA_VER_CFG_KEY, &ver);
        nvs_close(h);
    }
    return ver;
}

static void write_stored_config_version(uint32_t ver)
{
    nvs_handle_t h;
    if (nvs_open(OTA_VER_NVS_NAMESPACE, NVS_READWRITE, &h) == ESP_OK) {
        if (nvs_set_u32(h, OTA_VER_CFG_KEY, ver) == ESP_OK) {
            nvs_commit(h);
        } else {
            ESP_LOGW(TAG, "Failed to write config version to NVS");
        }
        nvs_close(h);
    } else {
        ESP_LOGW(TAG, "Failed to open NVS for config version write");
    }
}

static void handle_config_update(const char *data, int data_len)
{
    char *buf = malloc((size_t)data_len + 1);
    if (!buf) return;
    memcpy(buf, data, (size_t)data_len);
    buf[data_len] = '\0';

    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (!root) {
        ESP_LOGE(TAG, "Invalid JSON in config update");
        return;
    }

    const cJSON *json_obj = cJSON_GetObjectItem(root, "json");
    const cJSON *version  = cJSON_GetObjectItem(root, "version");
    const cJSON *hmac_hex = cJSON_GetObjectItem(root, "hmac");

    if (!cJSON_IsObject(json_obj) || !cJSON_IsNumber(version)) {
        ESP_LOGE(TAG, "Missing required fields in config update");
        cJSON_Delete(root);
        return;
    }

    /* Require security hardware for authenticated config OTA */
    if (!security_mgr_is_available()) {
        ESP_LOGE(TAG, "Security HW unavailable — rejecting config update");
        cJSON_Delete(root);
        if (s_client) {
            char ack[64];
            snprintf(ack, sizeof(ack), "{\"version\":%lu,\"status\":\"no_security_hw\"}",
                     (unsigned long)version->valueint);
            esp_mqtt_client_publish(s_client, "config/ack", ack, 0, 1, 0);
        }
        return;
    }

    if (!cJSON_IsString(hmac_hex)) {
        ESP_LOGE(TAG, "Missing HMAC in config update — rejecting");
        cJSON_Delete(root);
        if (s_client) {
            char ack[64];
            snprintf(ack, sizeof(ack), "{\"version\":%lu,\"status\":\"hmac_required\"}",
                     (unsigned long)version->valueint);
            esp_mqtt_client_publish(s_client, "config/ack", ack, 0, 1, 0);
        }
        return;
    }

    /* Verify HMAC */
    char *json_str = cJSON_PrintUnformatted(json_obj);
    if (!json_str) {
        cJSON_Delete(root);
        return;
    }

    uint8_t expected_hmac[32];
    int hmac_len = hex_to_bytes(hmac_hex->valuestring, expected_hmac, 32);
    if (hmac_len != 32) {
        ESP_LOGE(TAG, "Invalid HMAC length");
        cJSON_free(json_str);
        cJSON_Delete(root);
        return;
    }

    esp_err_t err = security_mgr_hmac_verify(
        ATECC_SLOT_CONFIG_HMAC,
        (const uint8_t *)json_str, strlen(json_str),
        expected_hmac);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Config HMAC verification failed — rejecting update");
        cJSON_free(json_str);
        cJSON_Delete(root);
        if (s_client) {
            char ack[64];
            snprintf(ack, sizeof(ack), "{\"version\":%lu,\"status\":\"hmac_failed\"}",
                     (unsigned long)version->valueint);
            esp_mqtt_client_publish(s_client, "config/ack", ack, 0, 1, 0);
        }
        return;
    }

    /* HMAC valid — check monotonic version before applying */
    uint32_t stored_ver = read_stored_config_version();
    uint32_t incoming_ver = (uint32_t)version->valueint;
    if (incoming_ver <= stored_ver) {
        ESP_LOGW(TAG, "Config version %lu rejected (stored %lu)",
                 (unsigned long)incoming_ver, (unsigned long)stored_ver);
        cJSON_free(json_str);
        cJSON_Delete(root);
        if (s_client) {
            char ack[96];
            snprintf(ack, sizeof(ack),
                     "{\"version\":%lu,\"status\":\"version_rejected\",\"stored_version\":%lu}",
                     (unsigned long)incoming_ver, (unsigned long)stored_ver);
            esp_mqtt_client_publish(s_client, "config/ack", ack, 0, 1, 0);
        }
        return;
    }

    /* Version OK — persist version counter BEFORE writing config so that
     * a reload failure cannot allow the same version to be replayed. */
    write_stored_config_version(incoming_ver);

    /* Write OTA config */
    err = config_manager_set_ota(json_str);
    cJSON_free(json_str);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to write OTA config: %s", esp_err_to_name(err));
        cJSON_Delete(root);
        return;
    }

    /* Reload config and pipelines */
    err = config_manager_reload();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Config reload failed — previous config retained");
        cJSON_Delete(root);
        return;
    }

    cJSON *new_cfg = config_manager_get();
    if (new_cfg) {
        /* Start pipelines BEFORE VPN to avoid memory contention.
         * VPN task allocates WireGuard netif/socket which can starve
         * MQTT ingress init if it runs first (no retry on init failure). */
        err = pipeline_router_reload(new_cfg);
        if (err == ESP_OK) {
            pipeline_router_start();
        }
        vpn_mgr_reload(new_cfg);
        cJSON_Delete(new_cfg);
    }

    ESP_LOGI(TAG, "Config update v%lu applied successfully (stored was %lu)",
             (unsigned long)incoming_ver, (unsigned long)stored_ver);

    /* Publish ACK */
    if (s_client) {
        char ack[64];
        snprintf(ack, sizeof(ack), "{\"version\":%lu,\"status\":\"ok\"}",
                 (unsigned long)incoming_ver);
        esp_mqtt_client_publish(s_client, "config/ack", ack, 0, 1, 0);
    }

    cJSON_Delete(root);
}

static void mqtt_event_handler(void *arg, esp_event_base_t base,
                               int32_t event_id, void *event_data)
{
    esp_mqtt_event_handle_t event = event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            ESP_LOGI(TAG, "OTA MQTT connected, subscribing to config/update");
            esp_mqtt_client_subscribe(s_client, "config/update", 1);
            break;

        case MQTT_EVENT_DATA: {
            /* Continuation fragments (current_data_offset > 0) have topic_len == 0
             * because ESP-IDF MQTT only delivers the topic with the first fragment.
             * Only check the topic on the first fragment; for continuations, check
             * that a reassembly is already in progress. */
            if (event->current_data_offset == 0) {
                if (event->topic_len == 0) break;
                if (event->topic_len != 13 ||
                    memcmp(event->topic, "config/update", 13) != 0) break;
            } else if (!s_reassembly_buf) {
                break;
            }

            /* Single-fragment fast path */
            if (event->current_data_offset == 0 &&
                event->data_len == event->total_data_len) {
                handle_config_update(event->data, event->data_len);
                break;
            }

            /* Multi-fragment reassembly */
            if (event->current_data_offset == 0) {
                free(s_reassembly_buf);
                s_reassembly_buf = malloc((size_t)event->total_data_len + 1);
                s_reassembly_off = 0;
                if (!s_reassembly_buf) {
                    ESP_LOGE(TAG, "OOM for config reassembly (%d bytes)",
                             event->total_data_len);
                    break;
                }
            }

            if (s_reassembly_buf) {
                if (event->current_data_offset + event->data_len >
                    event->total_data_len) {
                    ESP_LOGE(TAG, "Reassembly overflow: off=%d len=%d total=%d",
                             event->current_data_offset, event->data_len,
                             event->total_data_len);
                    free(s_reassembly_buf);
                    s_reassembly_buf = NULL;
                    s_reassembly_off = 0;
                    break;
                }
                memcpy(s_reassembly_buf + event->current_data_offset,
                       event->data, (size_t)event->data_len);
                s_reassembly_off += (size_t)event->data_len;

                if (s_reassembly_off >= (size_t)event->total_data_len) {
                    s_reassembly_buf[event->total_data_len] = '\0';
                    handle_config_update(s_reassembly_buf,
                                         event->total_data_len);
                    free(s_reassembly_buf);
                    s_reassembly_buf = NULL;
                    s_reassembly_off = 0;
                }
            }
            break;
        }

        case MQTT_EVENT_DISCONNECTED:
            ESP_LOGW(TAG, "OTA MQTT disconnected");
            free(s_reassembly_buf);
            s_reassembly_buf = NULL;
            s_reassembly_off = 0;
            break;

        default:
            break;
    }
}

esp_err_t ota_config_init(const char *broker_uri)
{
    if (!broker_uri) return ESP_ERR_INVALID_ARG;

    char client_id[32];
    snprintf(client_id, sizeof(client_id), "gw_ota_cfg_%08lx", (unsigned long)esp_random());

    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri      = broker_uri,
        .credentials.client_id   = client_id,
    };

    s_client = esp_mqtt_client_init(&mqtt_cfg);
    if (!s_client) return ESP_FAIL;

    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID,
                                   mqtt_event_handler, NULL);

    return esp_mqtt_client_start(s_client);
}

void ota_config_stop(void)
{
    if (s_client) {
        esp_mqtt_client_stop(s_client);
        esp_mqtt_client_destroy(s_client);
        s_client = NULL;
    }
    free(s_reassembly_buf);
    s_reassembly_buf = NULL;
    s_reassembly_off = 0;
}
