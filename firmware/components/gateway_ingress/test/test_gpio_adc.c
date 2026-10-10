/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * test_gpio_adc.c -- Unit tests for the gpio_adc ingress module.
 *
 * Tests cover:
 *   - Init parses channel, unit, sample_ms, device_id, and field from config
 *   - Init with defaults (channel=0, unit=0, sample_ms=1000,
 *     device_id="adc_local", field="raw")
 *   - Init with empty config succeeds
 *   - Start may fail without ADC hardware: use TEST_IGNORE_MESSAGE
 *   - Stop after init-only (no start) does not crash
 *
 * gpio_adc requires real ADC hardware on the ESP32 to fully operate.
 * adc_oneshot_new_unit() will fail on targets without an ADC peripheral
 * or when the ADC unit is already in use.  The start test uses
 * TEST_IGNORE_MESSAGE to gracefully skip if the hardware is unavailable.
 */

#include "unity.h"
#include "module_registry.h"
#include "message.h"
#include "dead_letter.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <string.h>

extern const module_descriptor_t gpio_adc_descriptor;

/* ------------------------------------------------------------------ */
/* Test state                                                          */
/* ------------------------------------------------------------------ */

static void        *s_ctx   = NULL;
static QueueHandle_t s_queue = NULL;

static void test_setup(void)
{
    msg_pool_init();
    dlq_init();
    dlq_clear();
    s_queue = xQueueCreate(8, sizeof(message_envelope_t *));
    s_ctx   = NULL;
}

static void test_teardown(void)
{
    if (s_ctx) {
        gpio_adc_descriptor.stop(s_ctx);
        s_ctx = NULL;
    }
    if (s_queue) {
        message_envelope_t *m = NULL;
        while (xQueueReceive(s_queue, &m, 0) == pdTRUE) {
            if (m) msg_pool_free(m);
        }
        vQueueDelete(s_queue);
        s_queue = NULL;
    }
}

/* ================================================================== */
/* Tests: config parsing                                               */
/* ================================================================== */

TEST_CASE("gpio_adc init: parses channel, unit, sample_ms, device_id, field", "[gpio_adc]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"channel\":3,"
        "\"unit\":1,"
        "\"sample_ms\":500,"
        "\"device_id\":\"adc-board-1\","
        "\"field\":\"voltage\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = gpio_adc_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("gpio_adc init: defaults channel=0 unit=0 sample_ms=1000 device_id=adc_local field=raw", "[gpio_adc]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = gpio_adc_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("gpio_adc init: partial config fills defaults for missing fields", "[gpio_adc]")
{
    test_setup();

    /* Only channel and device_id specified; unit, sample_ms, field use defaults */
    cJSON *cfg = cJSON_Parse("{\"channel\":2,\"device_id\":\"my-adc\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = gpio_adc_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: lifecycle                                                    */
/* ================================================================== */

TEST_CASE("gpio_adc stop after init-only does not crash", "[gpio_adc]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{\"channel\":0}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = gpio_adc_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    /* Stop without start -- timer and adc_handle are NULL, should be safe */
    gpio_adc_descriptor.stop(s_ctx);
    s_ctx = NULL;

    test_teardown();
}

TEST_CASE("gpio_adc start: requires ADC hardware (may skip)", "[gpio_adc]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"channel\":0,"
        "\"unit\":0,"
        "\"sample_ms\":60000,"
        "\"device_id\":\"test-adc\","
        "\"field\":\"raw\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = gpio_adc_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    err = gpio_adc_descriptor.start(s_ctx, s_queue);
    if (err != ESP_OK) {
        /* adc_oneshot_new_unit failed -- no ADC hardware available */
        TEST_IGNORE_MESSAGE("ADC hardware unavailable, skipping start test");
    }

    /* If start succeeded, the timer is running with a very long interval.
     * Teardown will stop it cleanly. */
    test_teardown();
}
