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

static const char *TAG = "unit_conv";

/* Linear transform: output = m * input + b */
typedef struct {
    char   field[32];
    char   output_label[32];
    double m;
    double b;
} unit_convert_ctx_t;

static esp_err_t unit_convert_init(const cJSON *config, void **ctx)
{
    unit_convert_ctx_t *c = calloc(1, sizeof(unit_convert_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *j;
    j = cJSON_GetObjectItem(config, "field");
    if (cJSON_IsString(j)) strlcpy(c->field, j->valuestring, sizeof(c->field));

    j = cJSON_GetObjectItem(config, "m");
    c->m = cJSON_IsNumber(j) ? j->valuedouble : 1.0;

    j = cJSON_GetObjectItem(config, "b");
    c->b = cJSON_IsNumber(j) ? j->valuedouble : 0.0;

    j = cJSON_GetObjectItem(config, "label");
    strlcpy(c->output_label,
            cJSON_IsString(j) ? j->valuestring : c->field,
            sizeof(c->output_label));

    ESP_LOGI(TAG, "unit_convert: %s -> %s (y = %.4f*x + %.4f)",
             c->field, c->output_label, c->m, c->b);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t unit_convert_process(void *ctx, message_envelope_t *msg)
{
    unit_convert_ctx_t *c = (unit_convert_ctx_t *)ctx;

    char buf[MSG_PAYLOAD_MAX + 1];
    size_t len = msg->payload_len < MSG_PAYLOAD_MAX ? msg->payload_len : MSG_PAYLOAD_MAX;
    memcpy(buf, msg->payload, len);
    buf[len] = '\0';

    cJSON *json = cJSON_Parse(buf);
    if (!json) return ESP_OK;

    cJSON *value = cJSON_GetObjectItem(json, c->field);
    if (cJSON_IsNumber(value)) {
        double converted = c->m * value->valuedouble + c->b;

        if (strcmp(c->field, c->output_label) != 0) {
            cJSON_AddNumberToObject(json, c->output_label, converted);
        } else {
            cJSON_SetNumberValue(value, converted);
        }

        char *out = cJSON_PrintUnformatted(json);
        if (out) {
            size_t out_len = strlen(out);
            if (out_len > MSG_PAYLOAD_MAX) out_len = MSG_PAYLOAD_MAX;
            memcpy(msg->payload, out, out_len);
            msg->payload_len = (uint16_t)out_len;
            cJSON_free(out);
        }
    }

    cJSON_Delete(json);
    return ESP_OK;
}

static void unit_convert_stop(void *ctx) { free(ctx); }

const module_descriptor_t unit_convert_descriptor = {
    .name    = "unit_convert",
    .type    = MODULE_TRANSFORM,
    .init    = unit_convert_init,
    .process = unit_convert_process,
    .stop    = unit_convert_stop,
};

