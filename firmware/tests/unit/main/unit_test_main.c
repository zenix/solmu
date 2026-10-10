/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* IoT Edge Gateway — Unity test runner.
 * This main is used when building the test subproject (from test/ directory).
 */
#include <stdio.h>
#include "unity.h"
#include "unity_test_runner.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_log.h"

void app_main(void)
{
    /*
     * Initialise the lwIP TCP/IP thread and the default event loop once,
     * before any test runs.  Tests that use BSD sockets (e.g. mqtt_listen
     * integration tests) require the TCP/IP stack to be up.  Tests that
     * do not use sockets are unaffected by this initialisation.
     */
    esp_netif_init();
    esp_event_loop_create_default();

    /*
     * Suppress noisy error logs from modules whose error paths are
     * intentionally exercised by unit tests (loopback MQTT servers,
     * missing-field validation, etc.).  These are expected and not
     * test failures.
     */
    esp_log_level_set("mqtt_client", ESP_LOG_NONE);
    esp_log_level_set("mqtt_pub", ESP_LOG_NONE);
    esp_log_level_set("mqtt_sub", ESP_LOG_NONE);
    esp_log_level_set("transport_base", ESP_LOG_NONE);
    esp_log_level_set("gcp_wif", ESP_LOG_NONE);

    printf("\n===== IoT Edge Gateway unit tests =====\n\n");
    UNITY_BEGIN();
    unity_run_all_tests();
    UNITY_END();
    printf("\n===== Tests complete. Exiting (no interactive menu to avoid watchdog). =====\n");
    /* Yield so idle task can run and task watchdog is fed; then sit in a loop. */
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
