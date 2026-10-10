/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "module_registry.h"
#include "message.h"
#include "device_registry.h"
#include "esp_log.h"
#include "cJSON.h"
#include <string.h>

static const char *TAG = "enrich";

typedef struct {
    bool add_device_id;
    bool add_tags;
    bool add_timestamp;
    bool add_topic;
} enrich_ctx_t;

static esp_err_t enrich_init(const cJSON *config, void **ctx)
{
    enrich_ctx_t *c = calloc(1, sizeof(enrich_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    c->add_device_id = true;
    c->add_timestamp = true;
    c->add_tags = false;
    c->add_topic = false;

    if (config) {
        const cJSON *j;
        j = cJSON_GetObjectItem(config, "device_id");
        if (cJSON_IsBool(j)) c->add_device_id = cJSON_IsTrue(j);

        j = cJSON_GetObjectItem(config, "tags");
        if (cJSON_IsBool(j)) c->add_tags = cJSON_IsTrue(j);

        j = cJSON_GetObjectItem(config, "timestamp");
        if (cJSON_IsBool(j)) c->add_timestamp = cJSON_IsTrue(j);

        j = cJSON_GetObjectItem(config, "topic");
        if (cJSON_IsBool(j)) c->add_topic = cJSON_IsTrue(j);
    }

    ESP_LOGI(TAG, "enrich_metadata: dev=%d tags=%d ts=%d topic=%d",
             c->add_device_id, c->add_tags, c->add_timestamp, c->add_topic);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t enrich_process(void *ctx, message_envelope_t *msg)
{
    enrich_ctx_t *c = (enrich_ctx_t *)ctx;

    char buf[MSG_PAYLOAD_MAX + 1];
    size_t len = msg->payload_len < MSG_PAYLOAD_MAX ? msg->payload_len : MSG_PAYLOAD_MAX;
    memcpy(buf, msg->payload, len);
    buf[len] = '\0';

    cJSON *json = cJSON_Parse(buf);
    if (!json) {
        json = cJSON_CreateObject();
        if (!json) return ESP_ERR_NO_MEM;
        /* Wrap raw payload as "data" field */
        cJSON_AddStringToObject(json, "data", buf);
    }

    if (c->add_device_id && msg->device_id[0]) {
        cJSON_AddStringToObject(json, "device_id", msg->device_id);
    }

    if (c->add_timestamp) {
        cJSON_AddNumberToObject(json, "timestamp_ms", msg->timestamp_ms);
    }

    if (c->add_topic && msg->topic[0]) {
        cJSON_AddStringToObject(json, "topic", msg->topic);
    }

    if (c->add_tags && msg->device_id[0]) {
        const device_entry_t *dev = device_registry_find(msg->device_id);
        if (dev && dev->tags[0]) {
            cJSON *tags = cJSON_Parse(dev->tags);
            if (tags) {
                cJSON_AddItemToObject(json, "tags", tags);
            }
        }
    }

    char *out = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);

    if (out) {
        size_t out_len = strlen(out);
        if (out_len > MSG_PAYLOAD_MAX) out_len = MSG_PAYLOAD_MAX;
        memcpy(msg->payload, out, out_len);
        msg->payload_len = (uint16_t)out_len;
        cJSON_free(out);
    }

    return ESP_OK;
}

static void enrich_stop(void *ctx) { free(ctx); }

const module_descriptor_t enrich_metadata_descriptor = {
    .name    = "enrich_metadata",
    .type    = MODULE_TRANSFORM,
    .init    = enrich_init,
    .process = enrich_process,
    .stop    = enrich_stop,
};

