/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Diagnostics reporter unit tests.
 *
 * diag_reporter_init() creates a FreeRTOS task that periodically logs
 * heap / pool / DLQ statistics.  The task depends on msg_pool and dlq
 * being initialised first.
 */
#include "unity.h"
#include "diag_reporter.h"
#include "message.h"
#include "dead_letter.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

TEST_CASE("diag_reporter init/stop lifecycle", "[diag_reporter]")
{
    /* Prerequisites: message pool and DLQ must be initialised */
    TEST_ASSERT_EQUAL(ESP_OK, msg_pool_init());
    TEST_ASSERT_EQUAL(ESP_OK, dlq_init());

    esp_err_t err = diag_reporter_init();
    TEST_ASSERT_EQUAL(ESP_OK, err);

    /* Let the diagnostics task run at least one cycle tick */
    vTaskDelay(pdMS_TO_TICKS(200));

    diag_reporter_stop();

    /* Allow the task to self-delete */
    vTaskDelay(pdMS_TO_TICKS(200));
}

TEST_CASE("diag_reporter_stop is safe when not initialised", "[diag_reporter]")
{
    /* Calling stop without a prior init must not crash */
    diag_reporter_stop();
}
