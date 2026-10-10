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
#include "esp_log.h"
#include "esp_random.h"
#include "mqtt_client.h"
#include "cJSON.h"
#include <string.h>

static const char *TAG = "mqtt_sub";

typedef struct {
    esp_mqtt_client_handle_t client;
    QueueHandle_t            out_queue;
    char                     broker[128];
    char                     topic[64];
    int                      qos;
    char                     username[64];
    char                     password[128];
    ingress_auth_store_t     auth_store;
    esp_mqtt_protocol_ver_t  protocol_ver;
    char                     pipeline_id[16];
    /* Per-instance receive counter (replaces a static local that was shared
     * across all mqtt_sub instances, causing a data race in multi-pipeline
     * scenarios). */
    uint32_t                 recv_count;
    char                     ca_cert_pem[2048];
    char                     client_cert_pem[2048];
    char                     client_key_pem[2048];
} mqtt_sub_ctx_t;

static void mqtt_event_handler(void *handler_args, esp_event_base_t base,
                               int32_t event_id, void *event_data)
{
    mqtt_sub_ctx_t *ctx = (mqtt_sub_ctx_t *)handler_args;
    esp_mqtt_event_handle_t event = event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            ESP_LOGI(TAG, "Connected to broker, subscribing to '%s'", ctx->topic);
            esp_mqtt_client_subscribe(ctx->client, ctx->topic, ctx->qos);
            break;

        case MQTT_EVENT_SUBSCRIBED:
            /* Host scripts can wait for this before publishing (avoids lost messages). */
            ESP_LOGI(TAG, "[SYSTEST] ingress subscribed");
            break;

        case MQTT_EVENT_DATA: {
            ctx->recv_count++;
            ESP_LOGI(TAG, "[SYSTEST] ingress recv %lu", (unsigned long)ctx->recv_count);
            message_envelope_t *msg = msg_pool_alloc((uint8_t)ctx->qos);
            if (!msg) {
                ESP_LOGW(TAG, "Pool exhausted, dropping message");
                break;
            }

            /* Copy topic */
            size_t topic_len = event->topic_len;
            if (topic_len >= sizeof(msg->topic)) topic_len = sizeof(msg->topic) - 1;
            memcpy(msg->topic, event->topic, topic_len);
            msg->topic[topic_len] = '\0';

            /* Copy payload */
            size_t data_len = event->data_len;
            if (data_len > MSG_PAYLOAD_MAX) data_len = MSG_PAYLOAD_MAX;
            memcpy(msg->payload, event->data, data_len);
            msg->payload_len = (uint16_t)data_len;

            strncpy(msg->source_id, "mqtt_sub", sizeof(msg->source_id) - 1);
            strncpy(msg->pipeline_id, ctx->pipeline_id, sizeof(msg->pipeline_id) - 1);

            /*
             * Device identification from auth store.
             * Catch-all: if a userpass or "none" entry exists, attribute all
             * messages to that device (no topic parsing needed).
             * psk/token: match device_id from the last topic segment.
             */
            if (ctx->auth_store.enabled) {
                const ingress_auth_entry_t *entry = NULL;

                /* Catch-all: if there is exactly ONE userpass/"none" entry,
                 * attribute all messages to that device (single-device pipeline).
                 * With multiple such entries, fall through to topic-based lookup
                 * so each message is attributed to the correct device. */
                int none_count = 0;
                ingress_auth_entry_t *none_entry = NULL;
                for (int i = 0; i < ctx->auth_store.count; i++) {
                    if (ctx->auth_store.entries[i].method == INGRESS_AUTH_USERPASS ||
                        ctx->auth_store.entries[i].method == INGRESS_AUTH_NONE) {
                        if (none_count == 0) none_entry = &ctx->auth_store.entries[i];
                        none_count++;
                    }
                }
                if (none_count == 1) {
                    entry = none_entry;
                }

                /* Multiple none/userpass entries, or psk/token — topic-based device lookup */
                if (!entry) {
                    const char *last_slash = strrchr(msg->topic, '/');
                    const char *dev_candidate = last_slash ? last_slash + 1 : msg->topic;
                    entry = ingress_auth_find(&ctx->auth_store, dev_candidate);

                    if (!entry) {
                        ESP_LOGW(TAG, "Unknown device '%s', routing to DLQ", dev_candidate);
                        dlq_push(msg, DLQ_REASON_AUTH_FAILED, 0);
                        msg_pool_free(msg);
                        break;
                    }
                }

                strncpy(msg->device_id, entry->device_id, sizeof(msg->device_id) - 1);
                msg->device_flags = DEV_FLAG_AUTHENTICATED | DEV_FLAG_KNOWN_DEVICE;
                device_registry_update_seen(entry->device_id);
            }

            /* Enqueue for pipeline processing (block until space — never drop). */
            if (xQueueSend(ctx->out_queue, &msg, portMAX_DELAY) != pdTRUE) {
                msg_pool_free(msg);
            }
            break;
        }

        case MQTT_EVENT_DISCONNECTED:
            ESP_LOGW(TAG, "Disconnected from broker");
            break;

        case MQTT_EVENT_ERROR:
            ESP_LOGE(TAG, "MQTT error type=%d", event->error_handle->error_type);
            break;

        default:
            break;
    }
}

static esp_err_t mqtt_sub_init(const cJSON *config, void **ctx)
{
    mqtt_sub_ctx_t *c = calloc(1, sizeof(mqtt_sub_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *broker = cJSON_GetObjectItem(config, "broker");
    if (cJSON_IsString(broker)) {
        strncpy(c->broker, broker->valuestring, sizeof(c->broker) - 1);
    } else {
        free(c);
        return ESP_ERR_INVALID_ARG;
    }

    const cJSON *topic = cJSON_GetObjectItem(config, "topic");
    if (cJSON_IsString(topic)) {
        strncpy(c->topic, topic->valuestring, sizeof(c->topic) - 1);
    }

    const cJSON *qos = cJSON_GetObjectItem(config, "qos");
    c->qos = cJSON_IsNumber(qos) ? qos->valueint : 0;

    const cJSON *j;

    j = cJSON_GetObjectItem(config, "username");
    if (cJSON_IsString(j)) strncpy(c->username, j->valuestring, sizeof(c->username) - 1);

    j = cJSON_GetObjectItem(config, "password");
    if (cJSON_IsString(j)) strncpy(c->password, j->valuestring, sizeof(c->password) - 1);

    ingress_auth_load(&c->auth_store, cJSON_GetObjectItem(config, "auth"));

    j = cJSON_GetObjectItem(config, "ca_cert_pem");
    if (cJSON_IsString(j)) strncpy(c->ca_cert_pem, j->valuestring, sizeof(c->ca_cert_pem) - 1);

    j = cJSON_GetObjectItem(config, "client_cert_pem");
    if (cJSON_IsString(j)) strncpy(c->client_cert_pem, j->valuestring, sizeof(c->client_cert_pem) - 1);

    j = cJSON_GetObjectItem(config, "client_key_pem");
    if (cJSON_IsString(j)) strncpy(c->client_key_pem, j->valuestring, sizeof(c->client_key_pem) - 1);

    const cJSON *ver = cJSON_GetObjectItem(config, "mqtt_version");
    if (cJSON_IsString(ver) && strcmp(ver->valuestring, "5") == 0) {
        c->protocol_ver = MQTT_PROTOCOL_V_5;
    } else {
        /* Default to MQTT 3.1.1 — covers "3.1.1", absent, and any unrecognised value */
        c->protocol_ver = MQTT_PROTOCOL_V_3_1_1;
    }

    *ctx = c;
    return ESP_OK;
}

static esp_err_t mqtt_sub_start(void *ctx, QueueHandle_t out_queue)
{
    mqtt_sub_ctx_t *c = (mqtt_sub_ctx_t *)ctx;
    c->out_queue = out_queue;

    char client_id[32];
    snprintf(client_id, sizeof(client_id), "gw_sub_%08lx", (unsigned long)esp_random());

    /* Resolve broker credentials: auth store userpass overrides top-level. */
    const char *mqtt_user = c->username[0] ? c->username : NULL;
    const char *mqtt_pass = c->password[0] ? c->password : NULL;
    for (int i = 0; i < c->auth_store.count; i++) {
        if (c->auth_store.entries[i].method == INGRESS_AUTH_USERPASS) {
            mqtt_user = c->auth_store.entries[i].username;
            mqtt_pass = c->auth_store.entries[i].password;
            break;
        }
    }

    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri                  = c->broker,
        .credentials.client_id               = client_id,
        .credentials.username                = mqtt_user,
        .credentials.authentication.password = mqtt_pass,
        .session.protocol_ver                = c->protocol_ver,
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
    if (!c->client) {
        ESP_LOGE(TAG, "Failed to init MQTT client");
        return ESP_FAIL;
    }

    esp_err_t err = esp_mqtt_client_register_event(c->client, ESP_EVENT_ANY_ID,
                                                   mqtt_event_handler, c);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to register MQTT event handler: %s", esp_err_to_name(err));
        esp_mqtt_client_destroy(c->client);
        c->client = NULL;
        return err;
    }

    err = esp_mqtt_client_start(c->client);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start MQTT client: %s", esp_err_to_name(err));
    }
    return err;
}

static void mqtt_sub_stop(void *ctx)
{
    mqtt_sub_ctx_t *c = (mqtt_sub_ctx_t *)ctx;
    if (c) {
        if (c->client) {
            esp_mqtt_client_stop(c->client);
            esp_mqtt_client_destroy(c->client);
        }
        memset(c, 0, sizeof(mqtt_sub_ctx_t));
        free(c);
    }
}

const module_descriptor_t mqtt_sub_descriptor = {
    .name    = "mqtt_sub",
    .type    = MODULE_INGRESS,
    .init    = mqtt_sub_init,
    .start   = mqtt_sub_start,
    .stop    = mqtt_sub_stop,
};
