/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ota_firmware_mqtt.h"
#include "ota_firmware.h"
#include "esp_log.h"
#include "esp_random.h"
#include "mqtt_client.h"
#include "cJSON.h"
#include "mbedtls/base64.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdlib.h>

static const char *TAG = "ota_fw_mqtt";

#define SUBSCRIBE_TOPIC  "config/firmware_update"
#define ACK_TOPIC        "config/firmware_ack"

static esp_mqtt_client_handle_t s_client;

/* ── Base64 decode (using mbedTLS) ────────────────────────────────────────── */

static int base64_decode_sig(const char *in, size_t in_len, uint8_t *out, size_t out_cap)
{
    size_t out_len = 0;
    if (mbedtls_base64_decode(out, out_cap, &out_len,
                              (const unsigned char *)in, in_len) != 0) {
        return -1;
    }
    return (int)out_len;
}

/* ── OTA task (runs firmware download on a dedicated task) ────────────────── */

typedef struct {
    char *url;
    uint8_t signature[64];
    bool has_signature;
} fw_ota_params_t;

static void publish_ack(const char *status, const char *detail)
{
    if (!s_client) return;
    char ack[256];
    if (detail && detail[0]) {
        snprintf(ack, sizeof(ack), "{\"status\":\"%s\",\"detail\":\"%s\"}", status, detail);
    } else {
        snprintf(ack, sizeof(ack), "{\"status\":\"%s\"}", status);
    }
    esp_mqtt_client_publish(s_client, ACK_TOPIC, ack, 0, 1, 0);
}

static void fw_ota_task(void *arg)
{
    fw_ota_params_t *p = (fw_ota_params_t *)arg;

    publish_ack("downloading", "");

    esp_err_t err = ota_firmware_start(
        p->url,
        p->has_signature ? p->signature : NULL,
        p->has_signature ? 64 : 0
    );

    if (err == ESP_OK) {
        /* ota_firmware_start reboots on success, so we only get here on failure */
        publish_ack("ok", "rebooting");
    } else {
        char detail[64];
        snprintf(detail, sizeof(detail), "%s", esp_err_to_name(err));
        publish_ack("failed", detail);
    }

    free(p->url);
    free(p);
    vTaskDelete(NULL);
}

/* ── MQTT message handler ─────────────────────────────────────────────────── */

static void handle_firmware_update(const char *data, int data_len)
{
    char *buf = malloc((size_t)data_len + 1);
    if (!buf) return;
    memcpy(buf, data, (size_t)data_len);
    buf[data_len] = '\0';

    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (!root) {
        ESP_LOGE(TAG, "Invalid JSON in firmware update message");
        publish_ack("failed", "invalid_json");
        return;
    }

    const cJSON *url_item = cJSON_GetObjectItem(root, "url");
    if (!cJSON_IsString(url_item) || !url_item->valuestring[0]) {
        ESP_LOGE(TAG, "Missing 'url' in firmware update message");
        publish_ack("failed", "missing_url");
        cJSON_Delete(root);
        return;
    }

    /* Parse optional base64 ECDSA signature */
    bool has_sig = false;
    uint8_t sig_bytes[64];
    const cJSON *sig_item = cJSON_GetObjectItem(root, "signature");
    if (cJSON_IsString(sig_item) && sig_item->valuestring[0]) {
        int decoded = base64_decode_sig(sig_item->valuestring,
                                         strlen(sig_item->valuestring),
                                         sig_bytes, sizeof(sig_bytes));
        if (decoded != 64) {
            ESP_LOGE(TAG, "Invalid signature: expected 64 bytes, got %d", decoded);
            publish_ack("failed", "invalid_signature_length");
            cJSON_Delete(root);
            return;
        }
        has_sig = true;
    }

    /* Allocate params for the OTA task */
    fw_ota_params_t *params = malloc(sizeof(fw_ota_params_t));
    if (!params) {
        cJSON_Delete(root);
        return;
    }
    params->url = strdup(url_item->valuestring);
    params->has_signature = has_sig;
    if (has_sig) {
        memcpy(params->signature, sig_bytes, 64);
    }

    cJSON_Delete(root);

    ESP_LOGI(TAG, "Firmware OTA triggered: %s (signature: %s)",
             params->url, has_sig ? "yes" : "no");

    /* Run OTA on a dedicated task with enough stack for HTTPS + crypto */
    BaseType_t ret = xTaskCreate(fw_ota_task, "fw_ota", 8192, params, 5, NULL);
    if (ret != pdPASS) {
        ESP_LOGE(TAG, "Failed to create firmware OTA task");
        publish_ack("failed", "task_create_failed");
        free(params->url);
        free(params);
    }
}

/* ── MQTT event handler ───────────────────────────────────────────────────── */

static void mqtt_event_handler(void *arg, esp_event_base_t base,
                               int32_t event_id, void *event_data)
{
    esp_mqtt_event_handle_t event = event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            ESP_LOGI(TAG, "Firmware OTA MQTT connected, subscribing to %s",
                     SUBSCRIBE_TOPIC);
            esp_mqtt_client_subscribe(s_client, SUBSCRIBE_TOPIC, 1);
            break;

        case MQTT_EVENT_DATA:
            if (event->topic_len == (int)strlen(SUBSCRIBE_TOPIC) &&
                memcmp(event->topic, SUBSCRIBE_TOPIC,
                       (size_t)event->topic_len) == 0) {
                handle_firmware_update(event->data, event->data_len);
            }
            break;

        case MQTT_EVENT_DISCONNECTED:
            ESP_LOGW(TAG, "Firmware OTA MQTT disconnected");
            break;

        default:
            break;
    }
}

/* ── Public API ───────────────────────────────────────────────────────────── */

esp_err_t ota_firmware_mqtt_init(const char *broker_uri)
{
    if (!broker_uri) return ESP_ERR_INVALID_ARG;

    char client_id[32];
    snprintf(client_id, sizeof(client_id), "gw_ota_fw_%08lx",
             (unsigned long)esp_random());

    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri    = broker_uri,
        .credentials.client_id = client_id,
    };

    s_client = esp_mqtt_client_init(&mqtt_cfg);
    if (!s_client) return ESP_FAIL;

    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID,
                                   mqtt_event_handler, NULL);

    return esp_mqtt_client_start(s_client);
}

void ota_firmware_mqtt_stop(void)
{
    if (s_client) {
        esp_mqtt_client_stop(s_client);
        esp_mqtt_client_destroy(s_client);
        s_client = NULL;
    }
}
