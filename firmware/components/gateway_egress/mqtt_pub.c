/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "module_registry.h"
#include "message.h"
#include "esp_log.h"
#include "esp_random.h"
#include "mqtt_client.h"
#include "cJSON.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "mqtt_pub";

typedef struct {
    esp_mqtt_client_handle_t client;
    char   broker[128];
    char   topic_template[64];
    int    qos;
    bool   connected;
    char   username[64];
    char   password[128];
    char   ca_cert_pem[2048];
    char   client_cert_pem[2048];
    char   client_key_pem[2048];
} mqtt_pub_ctx_t;

static void expand_topic(const char *tmpl, const char *device_id,
                         char *out, size_t out_len)
{
    const char *p = strstr(tmpl, "{device_id}");
    if (p && device_id[0]) {
        size_t prefix_len = (size_t)(p - tmpl);
        memcpy(out, tmpl, prefix_len);
        size_t dev_len = strlen(device_id);
        memcpy(out + prefix_len, device_id, dev_len);
        const char *suffix = p + 11;
        strncpy(out + prefix_len + dev_len, suffix, out_len - prefix_len - dev_len - 1);
        out[out_len - 1] = '\0';
    } else {
        strncpy(out, tmpl, out_len - 1);
        out[out_len - 1] = '\0';
    }
}

static void mqtt_pub_event_handler(void *handler_args, esp_event_base_t base,
                                   int32_t event_id, void *event_data)
{
    mqtt_pub_ctx_t *ctx = (mqtt_pub_ctx_t *)handler_args;

    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            ESP_LOGI(TAG, "Connected to broker %s", ctx->broker);
            ctx->connected = true;
            break;
        case MQTT_EVENT_DISCONNECTED:
            ESP_LOGW(TAG, "Disconnected from broker");
            ctx->connected = false;
            break;
        case MQTT_EVENT_ERROR: {
            esp_mqtt_event_handle_t event = event_data;
            ESP_LOGE(TAG, "MQTT error type=%d", event->error_handle->error_type);
            break;
        }
        default:
            break;
    }
}

static esp_err_t mqtt_pub_init(const cJSON *config, void **ctx)
{
    mqtt_pub_ctx_t *c = calloc(1, sizeof(mqtt_pub_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *j;
    j = cJSON_GetObjectItem(config, "broker");
    if (cJSON_IsString(j)) strncpy(c->broker, j->valuestring, sizeof(c->broker) - 1);

    j = cJSON_GetObjectItem(config, "topic");
    if (cJSON_IsString(j)) strncpy(c->topic_template, j->valuestring, sizeof(c->topic_template) - 1);

    j = cJSON_GetObjectItem(config, "qos");
    c->qos = cJSON_IsNumber(j) ? j->valueint : 0;

    j = cJSON_GetObjectItem(config, "username");
    if (cJSON_IsString(j)) strncpy(c->username, j->valuestring, sizeof(c->username) - 1);

    j = cJSON_GetObjectItem(config, "password");
    if (cJSON_IsString(j)) strncpy(c->password, j->valuestring, sizeof(c->password) - 1);

    j = cJSON_GetObjectItem(config, "ca_cert_pem");
    if (cJSON_IsString(j)) strncpy(c->ca_cert_pem, j->valuestring, sizeof(c->ca_cert_pem) - 1);

    j = cJSON_GetObjectItem(config, "client_cert_pem");
    if (cJSON_IsString(j)) strncpy(c->client_cert_pem, j->valuestring, sizeof(c->client_cert_pem) - 1);

    j = cJSON_GetObjectItem(config, "client_key_pem");
    if (cJSON_IsString(j)) strncpy(c->client_key_pem, j->valuestring, sizeof(c->client_key_pem) - 1);

    ESP_LOGI(TAG, "mqtt_pub: broker=%s topic=%s qos=%d",
             c->broker, c->topic_template, c->qos);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t mqtt_pub_start(void *ctx, QueueHandle_t out_queue)
{
    (void)out_queue;
    mqtt_pub_ctx_t *c = (mqtt_pub_ctx_t *)ctx;

    char client_id[32];
    snprintf(client_id, sizeof(client_id), "gw_pub_%08lx", (unsigned long)esp_random());

    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri       = c->broker,
        .credentials.client_id    = client_id,
        .credentials.username     = c->username[0] ? c->username : NULL,
        .credentials.authentication.password = c->password[0] ? c->password : NULL,
    };

    if (c->ca_cert_pem[0]) {
        mqtt_cfg.broker.verification.certificate = c->ca_cert_pem;
    }
    if (c->client_cert_pem[0]) {
        mqtt_cfg.credentials.authentication.certificate = c->client_cert_pem;
    }
    if (c->client_key_pem[0]) {
        mqtt_cfg.credentials.authentication.key = c->client_key_pem;
    }

    c->client = esp_mqtt_client_init(&mqtt_cfg);
    if (!c->client) return ESP_FAIL;

    esp_mqtt_client_register_event(c->client, ESP_EVENT_ANY_ID,
                                   mqtt_pub_event_handler, c);

    return esp_mqtt_client_start(c->client);
}

static esp_err_t mqtt_pub_send(void *ctx, const message_envelope_t *msg)
{
    mqtt_pub_ctx_t *c = (mqtt_pub_ctx_t *)ctx;

    if (!c->connected) {
        ESP_LOGW(TAG, "Not connected to broker — message dropped");
        return ESP_ERR_INVALID_STATE;
    }

    char topic[128];
    expand_topic(c->topic_template, msg->device_id, topic, sizeof(topic));

    int msg_id = esp_mqtt_client_publish(c->client, topic,
                                         (const char *)msg->payload,
                                         msg->payload_len, c->qos, 0);
    if (msg_id < 0) {
        ESP_LOGE(TAG, "Publish failed to '%s'", topic);
        return ESP_FAIL;
    }

    ESP_LOGD(TAG, "Published to '%s' (%d bytes, msg_id=%d)",
             topic, msg->payload_len, msg_id);
    return ESP_OK;
}

static void mqtt_pub_stop(void *ctx)
{
    mqtt_pub_ctx_t *c = (mqtt_pub_ctx_t *)ctx;
    if (c) {
        if (c->client) {
            esp_mqtt_client_stop(c->client);
            esp_mqtt_client_destroy(c->client);
        }
        memset(c, 0, sizeof(mqtt_pub_ctx_t));
        free(c);
    }
}

const module_descriptor_t mqtt_pub_descriptor = {
    .name  = "mqtt_pub",
    .type  = MODULE_EGRESS,
    .init  = mqtt_pub_init,
    .start = mqtt_pub_start,
    .send  = mqtt_pub_send,
    .stop  = mqtt_pub_stop,
};

