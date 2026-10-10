/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "message.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <string.h>

static const char *TAG = "msg_pool";

static message_envelope_t  s_pool[MSG_POOL_SIZE];
static SemaphoreHandle_t   s_mutex;
static SemaphoreHandle_t   s_avail_sem;
static msg_pool_stats_t    s_stats;
static bool                s_initialized;

esp_err_t msg_pool_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    s_mutex = xSemaphoreCreateMutex();
    if (!s_mutex) {
        return ESP_ERR_NO_MEM;
    }

    s_avail_sem = xSemaphoreCreateCounting(MSG_POOL_SIZE, MSG_POOL_SIZE);
    if (!s_avail_sem) {
        vSemaphoreDelete(s_mutex);
        return ESP_ERR_NO_MEM;
    }

    memset(s_pool, 0, sizeof(s_pool));
    memset(&s_stats, 0, sizeof(s_stats));
    s_initialized = true;

    ESP_LOGI(TAG, "Pool initialized: %d envelopes, %u bytes each, %u KB total",
             MSG_POOL_SIZE, (unsigned)sizeof(message_envelope_t),
             (unsigned)(sizeof(s_pool) / 1024));
    return ESP_OK;
}

message_envelope_t *msg_pool_alloc(uint8_t qos)
{
    if (!s_initialized) {
        return NULL;
    }

    TickType_t wait;
    if (qos >= 1) {
        wait = pdMS_TO_TICKS(BACKPRESSURE_MS);
    } else {
        wait = 0;
    }

    if (xSemaphoreTake(s_avail_sem, wait) != pdTRUE) {
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        if (qos >= 1) {
            s_stats.drop_qos1_count++;
            s_stats.backpressure_count++;
            ESP_LOGW(TAG, "QoS 1 drop after backpressure (drops=%lu)",
                     (unsigned long)s_stats.drop_qos1_count);
        } else {
            s_stats.drop_qos0_count++;
            ESP_LOGD(TAG, "QoS 0 drop (drops=%lu)",
                     (unsigned long)s_stats.drop_qos0_count);
        }
        xSemaphoreGive(s_mutex);
        return NULL;
    }

    xSemaphoreTake(s_mutex, portMAX_DELAY);

    message_envelope_t *msg = NULL;
    for (int i = 0; i < MSG_POOL_SIZE; i++) {
        if (!s_pool[i]._in_use) {
            s_pool[i]._in_use = true;
            msg = &s_pool[i];
            break;
        }
    }

    if (msg) {
        memset(msg->topic, 0, sizeof(msg->topic));
        msg->payload_len = 0;
        msg->timestamp_ms = xTaskGetTickCount() * portTICK_PERIOD_MS;
        msg->qos = qos;
        msg->flags = 0;
        msg->source_id[0] = '\0';
        msg->pipeline_id[0] = '\0';
        msg->device_id[0] = '\0';
        msg->device_flags = 0;

        s_stats.alloc_count++;
        uint32_t in_use = MSG_POOL_SIZE - uxSemaphoreGetCount(s_avail_sem);
        if (in_use > s_stats.high_watermark) {
            s_stats.high_watermark = in_use;
        }
    }

    xSemaphoreGive(s_mutex);
    return msg;
}

void msg_pool_free(message_envelope_t *msg)
{
    if (!msg || !s_initialized) {
        return;
    }

    if (msg < &s_pool[0] || msg > &s_pool[MSG_POOL_SIZE - 1]) {
        ESP_LOGE(TAG, "Attempt to free pointer outside pool");
        return;
    }

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (msg->_in_use) {
        msg->_in_use = false;
        s_stats.free_count++;
        xSemaphoreGive(s_avail_sem);
    } else {
        ESP_LOGE(TAG, "Double-free detected on pool slot %d",
                 (int)(msg - &s_pool[0]));
    }
    xSemaphoreGive(s_mutex);
}

uint32_t msg_pool_available(void)
{
    if (!s_initialized) {
        return 0;
    }
    return uxSemaphoreGetCount(s_avail_sem);
}

void msg_pool_get_stats(msg_pool_stats_t *stats)
{
    if (!stats) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    *stats = s_stats;
    xSemaphoreGive(s_mutex);
}

void msg_pool_reset_stats(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_stats.alloc_count = 0;
    s_stats.free_count = 0;
    s_stats.drop_qos0_count = 0;
    s_stats.drop_qos1_count = 0;
    s_stats.backpressure_count = 0;
    xSemaphoreGive(s_mutex);
}
