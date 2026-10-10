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

static const char *TAG = "dev_filter";

typedef struct {
    char allowed_ids[8][32];
    int  allowed_count;
    char required_tag_key[32];
    char required_tag_val[32];
    bool require_authenticated;
} device_filter_ctx_t;

static esp_err_t device_filter_init(const cJSON *config, void **ctx)
{
    device_filter_ctx_t *c = calloc(1, sizeof(device_filter_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *ids = cJSON_GetObjectItem(config, "device_ids");
    if (cJSON_IsArray(ids)) {
        const cJSON *id;
        cJSON_ArrayForEach(id, ids) {
            if (c->allowed_count >= 8) break;
            if (cJSON_IsString(id)) {
                strlcpy(c->allowed_ids[c->allowed_count], id->valuestring, sizeof(c->allowed_ids[0]));
                c->allowed_count++;
            }
        }
    }

    const cJSON *j;
    j = cJSON_GetObjectItem(config, "tag_key");
    if (cJSON_IsString(j)) strlcpy(c->required_tag_key, j->valuestring, sizeof(c->required_tag_key));

    j = cJSON_GetObjectItem(config, "tag_value");
    if (cJSON_IsString(j)) strlcpy(c->required_tag_val, j->valuestring, sizeof(c->required_tag_val));

    j = cJSON_GetObjectItem(config, "require_authenticated");
    c->require_authenticated = cJSON_IsTrue(j);

    ESP_LOGI(TAG, "device_filter: ids=%d tag=%s:%s auth_req=%d",
             c->allowed_count, c->required_tag_key, c->required_tag_val,
             c->require_authenticated);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t device_filter_process(void *ctx, message_envelope_t *msg)
{
    device_filter_ctx_t *c = (device_filter_ctx_t *)ctx;

    /* Check authentication requirement */
    if (c->require_authenticated && !(msg->device_flags & DEV_FLAG_AUTHENTICATED)) {
        return ESP_ERR_NOT_FOUND;
    }

    /* Check allowed device IDs whitelist */
    if (c->allowed_count > 0) {
        bool found = false;
        for (int i = 0; i < c->allowed_count; i++) {
            if (strcmp(msg->device_id, c->allowed_ids[i]) == 0) {
                found = true;
                break;
            }
        }
        if (!found) {
            ESP_LOGD(TAG, "Device '%s' not in whitelist — rejected", msg->device_id);
            return ESP_ERR_NOT_FOUND;
        }
    }

    /* Check tag match */
    if (c->required_tag_key[0] && msg->device_id[0]) {
        const device_entry_t *dev = device_registry_find(msg->device_id);
        if (dev && dev->tags[0]) {
            cJSON *tags = cJSON_Parse(dev->tags);
            if (tags) {
                const cJSON *val = cJSON_GetObjectItem(tags, c->required_tag_key);
                bool match = false;
                if (c->required_tag_val[0]) {
                    match = cJSON_IsString(val) &&
                            strcmp(val->valuestring, c->required_tag_val) == 0;
                } else {
                    match = (val != NULL);
                }
                cJSON_Delete(tags);
                if (!match) {
                    ESP_LOGD(TAG, "Device '%s' tag mismatch — rejected", msg->device_id);
                    return ESP_ERR_NOT_FOUND;
                }
            }
        }
    }

    return ESP_OK;
}

static void device_filter_stop(void *ctx) { free(ctx); }

const module_descriptor_t device_filter_descriptor = {
    .name    = "device_filter",
    .type    = MODULE_FILTER,
    .init    = device_filter_init,
    .process = device_filter_process,
    .stop    = device_filter_stop,
};

