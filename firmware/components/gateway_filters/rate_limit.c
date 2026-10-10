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

static const char *TAG = "rate_lim";

/* Token-bucket rate limiter */
typedef struct {
    uint32_t max_tokens;
    uint32_t refill_ms;       /* ms per token refill */
    char     key_field[16];   /* "device" or "topic" */

    /* Per-bucket state (simplified: single bucket for all, or per-device) */
    uint32_t tokens;
    uint32_t last_refill_ms;
} rate_limit_ctx_t;

static esp_err_t rate_limit_init(const cJSON *config, void **ctx)
{
    rate_limit_ctx_t *c = calloc(1, sizeof(rate_limit_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *j;
    j = cJSON_GetObjectItem(config, "max_tokens");
    c->max_tokens = cJSON_IsNumber(j) ? (uint32_t)j->valueint : 10;

    j = cJSON_GetObjectItem(config, "refill_ms");
    c->refill_ms = cJSON_IsNumber(j) ? (uint32_t)j->valueint : 1000;

    j = cJSON_GetObjectItem(config, "key");
    strlcpy(c->key_field, cJSON_IsString(j) ? j->valuestring : "device",
            sizeof(c->key_field));

    c->tokens = c->max_tokens;
    c->last_refill_ms = xTaskGetTickCount() * portTICK_PERIOD_MS;

    ESP_LOGI(TAG, "rate_limit: max=%lu refill=%lums key=%s",
             (unsigned long)c->max_tokens, (unsigned long)c->refill_ms, c->key_field);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t rate_limit_process(void *ctx, message_envelope_t *msg)
{
    rate_limit_ctx_t *c = (rate_limit_ctx_t *)ctx;

    uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;

    /* Refill tokens */
    if (c->refill_ms > 0) {
        uint32_t elapsed = now - c->last_refill_ms;
        uint32_t new_tokens = elapsed / c->refill_ms;
        if (new_tokens > 0) {
            c->tokens += new_tokens;
            if (c->tokens > c->max_tokens) c->tokens = c->max_tokens;
            c->last_refill_ms = now;
        }
    }

    if (c->tokens > 0) {
        c->tokens--;
        return ESP_OK;
    }

    ESP_LOGD(TAG, "Rate limited: device=%s topic=%s", msg->device_id, msg->topic);
    return ESP_ERR_NOT_FOUND;
}

static void rate_limit_stop(void *ctx) { free(ctx); }

const module_descriptor_t rate_limit_descriptor = {
    .name    = "rate_limit",
    .type    = MODULE_FILTER,
    .init    = rate_limit_init,
    .process = rate_limit_process,
    .stop    = rate_limit_stop,
};

