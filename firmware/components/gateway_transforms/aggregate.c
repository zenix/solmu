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

static const char *TAG = "aggregate";

typedef struct {
    char     field[32];
    int      window_count;    /* aggregate over N messages (0 = time-based) */
    uint32_t window_ms;       /* aggregate over T milliseconds (0 = count-based) */

    double   sum;
    double   min_val;
    double   max_val;
    int      count;
    uint32_t window_start_ms;
} aggregate_ctx_t;

static esp_err_t aggregate_init(const cJSON *config, void **ctx)
{
    aggregate_ctx_t *c = calloc(1, sizeof(aggregate_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *j;
    j = cJSON_GetObjectItem(config, "field");
    if (cJSON_IsString(j)) strncpy(c->field, j->valuestring, sizeof(c->field) - 1);

    j = cJSON_GetObjectItem(config, "window_count");
    c->window_count = cJSON_IsNumber(j) ? j->valueint : 0;

    j = cJSON_GetObjectItem(config, "window_ms");
    c->window_ms = cJSON_IsNumber(j) ? (uint32_t)j->valueint : 0;

    if (c->window_count == 0 && c->window_ms == 0) {
        c->window_count = 10;
    }

    c->min_val = INFINITY;
    c->max_val = -INFINITY;
    c->window_start_ms = xTaskGetTickCount() * portTICK_PERIOD_MS;

    ESP_LOGI(TAG, "aggregate: field=%s count=%d ms=%lu",
             c->field, c->window_count, (unsigned long)c->window_ms);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t aggregate_process(void *ctx, message_envelope_t *msg)
{
    aggregate_ctx_t *c = (aggregate_ctx_t *)ctx;

    char buf[MSG_PAYLOAD_MAX + 1];
    size_t len = msg->payload_len < MSG_PAYLOAD_MAX ? msg->payload_len : MSG_PAYLOAD_MAX;
    memcpy(buf, msg->payload, len);
    buf[len] = '\0';

    cJSON *json = cJSON_Parse(buf);
    if (!json) return ESP_OK;

    cJSON *val = cJSON_GetObjectItem(json, c->field);
    if (cJSON_IsNumber(val)) {
        double v = val->valuedouble;
        c->sum += v;
        c->count++;
        if (v < c->min_val) c->min_val = v;
        if (v > c->max_val) c->max_val = v;
    }
    cJSON_Delete(json);

    /* Check if window is complete */
    bool emit = false;
    uint32_t now_ms = xTaskGetTickCount() * portTICK_PERIOD_MS;

    if (c->window_count > 0 && c->count >= c->window_count) {
        emit = true;
    }
    if (c->window_ms > 0 && (now_ms - c->window_start_ms) >= c->window_ms) {
        emit = true;
    }

    if (!emit) {
        /* Suppress this message — accumulate */
        return ESP_ERR_NOT_FOUND;  /* signals filter to not pass through */
    }

    /* Emit aggregate result */
    double avg = c->count > 0 ? c->sum / c->count : 0;

    cJSON *result = cJSON_CreateObject();
    cJSON_AddNumberToObject(result, "avg", avg);
    cJSON_AddNumberToObject(result, "min", c->min_val);
    cJSON_AddNumberToObject(result, "max", c->max_val);
    cJSON_AddNumberToObject(result, "count", c->count);

    char *out = cJSON_PrintUnformatted(result);
    cJSON_Delete(result);

    if (out) {
        size_t out_len = strlen(out);
        if (out_len > MSG_PAYLOAD_MAX) out_len = MSG_PAYLOAD_MAX;
        memcpy(msg->payload, out, out_len);
        msg->payload_len = (uint16_t)out_len;
        cJSON_free(out);
    }

    /* Reset window */
    c->sum = 0;
    c->min_val = INFINITY;
    c->max_val = -INFINITY;
    c->count = 0;
    c->window_start_ms = now_ms;

    return ESP_OK;
}

static void aggregate_stop(void *ctx) { free(ctx); }

const module_descriptor_t aggregate_descriptor = {
    .name    = "aggregate",
    .type    = MODULE_TRANSFORM,
    .init    = aggregate_init,
    .process = aggregate_process,
    .stop    = aggregate_stop,
};

