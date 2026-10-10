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
#include <math.h>

static const char *TAG = "range_chk";

typedef struct {
    char   field[32];
    double min;
    double max;
} range_check_ctx_t;

static esp_err_t range_check_init(const cJSON *config, void **ctx)
{
    range_check_ctx_t *c = calloc(1, sizeof(range_check_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *field = cJSON_GetObjectItem(config, "field");
    if (cJSON_IsString(field)) {
        strlcpy(c->field, field->valuestring, sizeof(c->field));
    }

    const cJSON *min_j = cJSON_GetObjectItem(config, "min");
    c->min = cJSON_IsNumber(min_j) ? min_j->valuedouble : -INFINITY;

    const cJSON *max_j = cJSON_GetObjectItem(config, "max");
    c->max = cJSON_IsNumber(max_j) ? max_j->valuedouble : INFINITY;

    ESP_LOGI(TAG, "range_check: field='%s' min=%.2f max=%.2f", c->field, c->min, c->max);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t range_check_process(void *ctx, message_envelope_t *msg)
{
    range_check_ctx_t *c = (range_check_ctx_t *)ctx;

    /* Parse JSON payload to extract the target field */
    char buf[MSG_PAYLOAD_MAX + 1];
    size_t len = msg->payload_len < MSG_PAYLOAD_MAX ? msg->payload_len : MSG_PAYLOAD_MAX;
    memcpy(buf, msg->payload, len);
    buf[len] = '\0';

    cJSON *json = cJSON_Parse(buf);
    if (!json) {
        ESP_LOGW(TAG, "Payload is not valid JSON");
        return ESP_ERR_INVALID_ARG;
    }

    const cJSON *value = cJSON_GetObjectItem(json, c->field);
    if (!cJSON_IsNumber(value)) {
        ESP_LOGD(TAG, "Field '%s' not found or not numeric — passing through", c->field);
        cJSON_Delete(json);
        return ESP_OK;
    }

    double v = value->valuedouble;
    cJSON_Delete(json);

    if (v < c->min || v > c->max) {
        ESP_LOGD(TAG, "Value %.2f outside [%.2f, %.2f] — rejected", v, c->min, c->max);
        return ESP_ERR_NOT_FOUND;  /* signals "filtered out" to router */
    }

    return ESP_OK;
}

static void range_check_stop(void *ctx)
{
    free(ctx);
}

const module_descriptor_t range_check_descriptor = {
    .name    = "range_check",
    .type    = MODULE_FILTER,
    .init    = range_check_init,
    .process = range_check_process,
    .stop    = range_check_stop,
};

