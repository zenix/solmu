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

static const char *TAG = "change_det";

/* Dead-band change detector: forward only if value changed >= delta */
typedef struct {
    char   field[32];
    double delta;
    double last_value;
    bool   has_last;
} change_detect_ctx_t;

static esp_err_t change_detect_init(const cJSON *config, void **ctx)
{
    change_detect_ctx_t *c = calloc(1, sizeof(change_detect_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *j;
    j = cJSON_GetObjectItem(config, "field");
    if (cJSON_IsString(j)) strlcpy(c->field, j->valuestring, sizeof(c->field));

    j = cJSON_GetObjectItem(config, "delta");
    c->delta = cJSON_IsNumber(j) ? j->valuedouble : 1.0;

    ESP_LOGI(TAG, "change_detect: field='%s' delta=%.4f", c->field, c->delta);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t change_detect_process(void *ctx, message_envelope_t *msg)
{
    change_detect_ctx_t *c = (change_detect_ctx_t *)ctx;

    char buf[MSG_PAYLOAD_MAX + 1];
    size_t len = msg->payload_len < MSG_PAYLOAD_MAX ? msg->payload_len : MSG_PAYLOAD_MAX;
    memcpy(buf, msg->payload, len);
    buf[len] = '\0';

    cJSON *json = cJSON_Parse(buf);
    if (!json) return ESP_OK;

    cJSON *val = cJSON_GetObjectItem(json, c->field);
    if (!cJSON_IsNumber(val)) {
        cJSON_Delete(json);
        return ESP_OK;
    }

    double current = val->valuedouble;
    cJSON_Delete(json);

    if (!c->has_last) {
        c->last_value = current;
        c->has_last = true;
        return ESP_OK;  /* first value always passes */
    }

    if (fabs(current - c->last_value) >= c->delta) {
        c->last_value = current;
        return ESP_OK;
    }

    ESP_LOGD(TAG, "Value %.4f within deadband (last=%.4f delta=%.4f) — suppressed",
             current, c->last_value, c->delta);
    return ESP_ERR_NOT_FOUND;
}

static void change_detect_stop(void *ctx) { free(ctx); }

const module_descriptor_t change_detect_descriptor = {
    .name    = "change_detect",
    .type    = MODULE_FILTER,
    .init    = change_detect_init,
    .process = change_detect_process,
    .stop    = change_detect_stop,
};

