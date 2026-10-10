/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "module_registry.h"
#include "message.h"
#include "esp_log.h"
#include "cJSON.h"
#include <string.h>

static const char *TAG = "json_map";

/* Mapping entry: rename from -> to, or drop if to is empty */
typedef struct {
    char from[32];
    char to[32];
} field_mapping_t;

typedef struct {
    field_mapping_t mappings[16];
    int             count;
} json_map_ctx_t;

static esp_err_t json_map_init(const cJSON *config, void **ctx)
{
    json_map_ctx_t *c = calloc(1, sizeof(json_map_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *mappings = cJSON_GetObjectItem(config, "mappings");
    if (cJSON_IsArray(mappings)) {
        const cJSON *m;
        cJSON_ArrayForEach(m, mappings) {
            if (c->count >= 16) break;
            const cJSON *from = cJSON_GetObjectItem(m, "from");
            const cJSON *to = cJSON_GetObjectItem(m, "to");
            if (cJSON_IsString(from)) {
                strlcpy(c->mappings[c->count].from, from->valuestring, sizeof(c->mappings[0].from));
                if (cJSON_IsString(to)) {
                    strlcpy(c->mappings[c->count].to, to->valuestring, sizeof(c->mappings[0].to));
                }
                c->count++;
            }
        }
    }

    ESP_LOGI(TAG, "json_map: %d field mappings", c->count);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t json_map_process(void *ctx, message_envelope_t *msg)
{
    json_map_ctx_t *c = (json_map_ctx_t *)ctx;

    char buf[MSG_PAYLOAD_MAX + 1];
    size_t len = msg->payload_len < MSG_PAYLOAD_MAX ? msg->payload_len : MSG_PAYLOAD_MAX;
    memcpy(buf, msg->payload, len);
    buf[len] = '\0';

    cJSON *json = cJSON_Parse(buf);
    if (!json) return ESP_OK;

    for (int i = 0; i < c->count; i++) {
        cJSON *item = cJSON_DetachItemFromObject(json, c->mappings[i].from);
        if (item) {
            if (c->mappings[i].to[0]) {
                cJSON_AddItemToObject(json, c->mappings[i].to, item);
            } else {
                cJSON_Delete(item); /* drop the field */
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

static void json_map_stop(void *ctx) { free(ctx); }

const module_descriptor_t json_map_descriptor = {
    .name    = "json_map",
    .type    = MODULE_TRANSFORM,
    .init    = json_map_init,
    .process = json_map_process,
    .stop    = json_map_stop,
};

