/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "dead_letter.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <string.h>

static const char *TAG = "dlq";

static dlq_entry_t       s_ring[DLQ_SIZE];
static int               s_head;
static int               s_count;
static SemaphoreHandle_t s_mutex;
static dlq_stats_t       s_stats;
static bool              s_initialized;

esp_err_t dlq_init(void)
{
    if (s_initialized) return ESP_OK;

    s_mutex = xSemaphoreCreateMutex();
    if (!s_mutex) return ESP_ERR_NO_MEM;

    memset(s_ring, 0, sizeof(s_ring));
    memset(&s_stats, 0, sizeof(s_stats));
    s_head = 0;
    s_count = 0;
    s_initialized = true;

    ESP_LOGI(TAG, "Dead-letter queue initialized (capacity %d)", DLQ_SIZE);
    return ESP_OK;
}

esp_err_t dlq_push(const message_envelope_t *msg, dlq_reason_t reason,
                   uint8_t retry_count)
{
    if (!s_initialized) return ESP_ERR_INVALID_STATE;

    xSemaphoreTake(s_mutex, portMAX_DELAY);

    dlq_entry_t *entry = &s_ring[s_head];
    memset(entry, 0, sizeof(*entry));

    if (msg) {
        strlcpy(entry->topic, msg->topic, sizeof(entry->topic));
        strlcpy(entry->device_id, msg->device_id, sizeof(entry->device_id));
        strlcpy(entry->pipeline_id, msg->pipeline_id, sizeof(entry->pipeline_id));
        strlcpy(entry->source_id, msg->source_id, sizeof(entry->source_id));
        entry->timestamp_ms = msg->timestamp_ms;
        entry->payload_len = msg->payload_len;
        size_t head_len = msg->payload_len < sizeof(entry->payload_head)
                          ? msg->payload_len : sizeof(entry->payload_head);
        memcpy(entry->payload_head, msg->payload, head_len);
    } else {
        entry->timestamp_ms = xTaskGetTickCount() * portTICK_PERIOD_MS;
    }

    entry->reason = reason;
    entry->retry_count = retry_count;

    s_head = (s_head + 1) % DLQ_SIZE;
    if (s_count < DLQ_SIZE) {
        s_count++;
    } else {
        s_stats.overflow_count++;
    }

    s_stats.total_entries++;
    if ((int)reason < 5) {
        s_stats.counts_by_reason[(int)reason]++;
    }

    ESP_LOGD(TAG, "DLQ push: reason=%s topic='%s' device='%s'",
             dlq_reason_str(reason),
             entry->topic, entry->device_id);

    xSemaphoreGive(s_mutex);
    return ESP_OK;
}

int dlq_count(void)
{
    if (!s_initialized) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    int n = s_count;
    xSemaphoreGive(s_mutex);
    return n;
}

const dlq_entry_t *dlq_peek(int index)
{
    if (!s_initialized) return NULL;

    xSemaphoreTake(s_mutex, portMAX_DELAY);

    if (index < 0 || index >= s_count) {
        xSemaphoreGive(s_mutex);
        return NULL;
    }

    /* oldest entry first */
    int actual;
    if (s_count < DLQ_SIZE) {
        actual = index;
    } else {
        actual = (s_head + index) % DLQ_SIZE;
    }

    const dlq_entry_t *entry = &s_ring[actual];
    xSemaphoreGive(s_mutex);
    return entry;
}

void dlq_clear(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_head = 0;
    s_count = 0;
    memset(s_ring, 0, sizeof(s_ring));
    xSemaphoreGive(s_mutex);
}

void dlq_get_stats(dlq_stats_t *stats)
{
    if (!stats) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    *stats = s_stats;
    xSemaphoreGive(s_mutex);
}

void dlq_dump_serial(void)
{
    int count = dlq_count();
    ESP_LOGI(TAG, "=== Dead-Letter Queue (%d entries) ===", count);
    for (int i = 0; i < count; i++) {
        const dlq_entry_t *e = dlq_peek(i);
        if (!e) continue;
        ESP_LOGI(TAG, "[%d] reason=%s topic='%s' device='%s' t=%lu retries=%d payload_len=%u",
                 i, dlq_reason_str(e->reason),
                 e->topic, e->device_id,
                 (unsigned long)e->timestamp_ms,
                 e->retry_count, e->payload_len);
    }
    dlq_stats_t st;
    dlq_get_stats(&st);
    ESP_LOGI(TAG, "Stats: total=%lu overflow=%lu auth=%lu filt=%lu egress=%lu pool=%lu stage=%lu",
             (unsigned long)st.total_entries,
             (unsigned long)st.overflow_count,
             (unsigned long)st.counts_by_reason[0],
             (unsigned long)st.counts_by_reason[1],
             (unsigned long)st.counts_by_reason[2],
             (unsigned long)st.counts_by_reason[3],
             (unsigned long)st.counts_by_reason[4]);
}
