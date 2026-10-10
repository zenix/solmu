/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "module_registry.h"
#include "message.h"
#include "esp_log.h"
#include "cJSON.h"
#include "mbedtls/sha256.h"
#include <string.h>

static const char *TAG = "dedup";

#define DEDUP_TABLE_SIZE 32

typedef struct {
    uint32_t window_ms;
    struct {
        uint8_t  hash[8];   /* truncated SHA-256 of device_id + payload */
        uint32_t timestamp;
    } table[DEDUP_TABLE_SIZE];
    int head;
} deduplicate_ctx_t;

static void compute_hash(const message_envelope_t *msg, uint8_t out[8])
{
    uint8_t full[32];
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts(&sha, 0);
    mbedtls_sha256_update(&sha, (const uint8_t *)msg->device_id, strlen(msg->device_id));
    mbedtls_sha256_update(&sha, msg->payload, msg->payload_len);
    mbedtls_sha256_finish(&sha, full);
    mbedtls_sha256_free(&sha);
    memcpy(out, full, 8);
}

static esp_err_t dedup_init(const cJSON *config, void **ctx)
{
    deduplicate_ctx_t *c = calloc(1, sizeof(deduplicate_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *j = cJSON_GetObjectItem(config, "window_ms");
    c->window_ms = cJSON_IsNumber(j) ? (uint32_t)j->valueint : 5000;

    ESP_LOGI(TAG, "deduplicate: window=%lums", (unsigned long)c->window_ms);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t dedup_process(void *ctx, message_envelope_t *msg)
{
    deduplicate_ctx_t *c = (deduplicate_ctx_t *)ctx;

    uint8_t hash[8];
    compute_hash(msg, hash);
    uint32_t now = msg->timestamp_ms;

    /* Check for duplicate within window */
    for (int i = 0; i < DEDUP_TABLE_SIZE; i++) {
        if (c->table[i].timestamp == 0) continue;
        if ((now - c->table[i].timestamp) > c->window_ms) continue;
        if (memcmp(c->table[i].hash, hash, 8) == 0) {
            ESP_LOGD(TAG, "Duplicate detected — suppressed");
            return ESP_ERR_NOT_FOUND;
        }
    }

    /* Record this message */
    memcpy(c->table[c->head].hash, hash, 8);
    c->table[c->head].timestamp = now;
    c->head = (c->head + 1) % DEDUP_TABLE_SIZE;

    return ESP_OK;
}

static void dedup_stop(void *ctx) { free(ctx); }

const module_descriptor_t deduplicate_descriptor = {
    .name    = "deduplicate",
    .type    = MODULE_FILTER,
    .init    = dedup_init,
    .process = dedup_process,
    .stop    = dedup_stop,
};

