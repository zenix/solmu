/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "diag_reporter.h"
#include "dead_letter.h"
#include "message.h"
#include "pipeline_router.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "diag";

#define DIAG_INTERVAL_MS  30000
#define DIAG_STACK_SIZE   4096

static TaskHandle_t s_task;
static volatile bool s_running;

static void diag_task(void *arg)
{
    ESP_LOGI(TAG, "Diagnostics task started (interval %ds)", DIAG_INTERVAL_MS / 1000);

    while (s_running) {
        vTaskDelay(pdMS_TO_TICKS(DIAG_INTERVAL_MS));

        /* Heap stats */
        size_t free_heap = esp_get_free_heap_size();
        size_t min_heap = esp_get_minimum_free_heap_size();

        /* Message pool stats */
        msg_pool_stats_t pool_stats;
        msg_pool_get_stats(&pool_stats);

        /* DLQ stats */
        dlq_stats_t dlq_stats;
        dlq_get_stats(&dlq_stats);

        /* Wi-Fi RSSI */
        int8_t rssi = 0;
        wifi_ap_record_t ap_info;
        if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) {
            rssi = ap_info.rssi;
        }

        ESP_LOGI(TAG,
                 "heap=%u/%u pool_avail=%lu pool_hwm=%lu "
                 "drops_q0=%lu drops_q1=%lu dlq=%d dlq_total=%lu rssi=%d",
                 (unsigned)free_heap, (unsigned)min_heap,
                 (unsigned long)msg_pool_available(),
                 (unsigned long)pool_stats.high_watermark,
                 (unsigned long)pool_stats.drop_qos0_count,
                 (unsigned long)pool_stats.drop_qos1_count,
                 dlq_count(),
                 (unsigned long)dlq_stats.total_entries,
                 rssi);

        pipeline_router_dump_status();
    }

    vTaskDelete(NULL);
}

esp_err_t diag_reporter_init(void)
{
    s_running = true;

    BaseType_t ret = xTaskCreate(diag_task, "diagnostics",
                                 DIAG_STACK_SIZE, NULL, 1, &s_task);
    if (ret != pdPASS) {
        ESP_LOGE(TAG, "Failed to create diagnostics task");
        return ESP_FAIL;
    }

    return ESP_OK;
}

void diag_reporter_stop(void)
{
    s_running = false;
    if (s_task) {
        vTaskDelay(pdMS_TO_TICKS(100));
        s_task = NULL;
    }
}
