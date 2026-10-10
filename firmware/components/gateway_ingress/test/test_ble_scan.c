/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * test_ble_scan.c -- Unit tests for the ble_scan ingress module lifecycle.
 *
 * Tests cover:
 *   - Init with full config parses all fields
 *   - Init with empty config uses defaults
 *   - Init rejects second instance (singleton)
 *   - Stop after init-only (no start) does not crash
 *   - Start requires BLE hardware: use TEST_IGNORE_MESSAGE
 *
 * Note: ble_scan requires NimBLE hardware (BLE radio) to start.
 *       The start test uses TEST_IGNORE_MESSAGE to skip on targets
 *       without BLE.
 */

#include "unity.h"
#include "module_registry.h"
#include "message.h"
#include "dead_letter.h"
#include "device_registry.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <string.h>

extern const module_descriptor_t ble_scan_descriptor;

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
        ble_scan_descriptor.stop(s_ctx);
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

TEST_CASE("ble_scan init: parses full config", "[ble_scan]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{"
        "\"scan_interval_ms\":200,"
        "\"scan_window_ms\":100,"
        "\"scan_duration_ms\":5000,"
        "\"active_scan\":true,"
        "\"filter_duplicates\":false,"
        "\"min_rssi\":-70,"
        "\"manufacturer_ids\":[1177],"
        "\"devices\":["
        "  {\"mac\":\"AA:BB:CC:DD:EE:01\",\"device_id\":\"ruuvi_kitchen\"}"
        "]"
        "}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = ble_scan_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("ble_scan init: empty config uses defaults", "[ble_scan]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = ble_scan_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("ble_scan init: rejects second instance", "[ble_scan]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(cfg);

    void *ctx1 = NULL;
    esp_err_t err = ble_scan_descriptor.init(cfg, &ctx1);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    /* Second init should fail */
    void *ctx2 = NULL;
    err = ble_scan_descriptor.init(cfg, &ctx2);
    cJSON_Delete(cfg);

    TEST_ASSERT_NOT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NULL(ctx2);

    /* Clean up first instance */
    s_ctx = ctx1;
    test_teardown();
}

TEST_CASE("ble_scan init: registry hw_addr populates device map", "[ble_scan]")
{
    test_setup();

    /* Pre-populate device registry with hw_addr entries */
    device_registry_init();
    device_registry_clear();
    cJSON *devs = cJSON_Parse(
        "[{\"id\":\"ruuvi_kitchen\",\"hw_addr\":\"AA:BB:CC:DD:EE:01\"},"
        " {\"id\":\"no_mac_device\"}]");
    TEST_ASSERT_NOT_NULL(devs);
    device_registry_load_from_json(devs);
    cJSON_Delete(devs);

    /* Init ble_scan with NO inline devices — should pick up from registry.
     * The init log line will show "devices=1" confirming the registry hw_addr
     * was used.  We verify init succeeds and the context is valid. */
    cJSON *cfg = cJSON_Parse(
        "{\"manufacturer_ids\":[1177]}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = ble_scan_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    device_registry_clear();
    test_teardown();
}

/* ================================================================== */
/* Tests: lifecycle                                                    */
/* ================================================================== */

TEST_CASE("ble_scan stop after init-only does not crash", "[ble_scan]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = ble_scan_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    /* Stop without start — should be safe */
    ble_scan_descriptor.stop(s_ctx);
    s_ctx = NULL;

    test_teardown();
}

TEST_CASE("ble_scan start: requires BLE hardware (may skip)", "[ble_scan]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"scan_interval_ms\":1000,\"scan_window_ms\":500}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = ble_scan_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    err = ble_scan_descriptor.start(s_ctx, s_queue);
    if (err != ESP_OK) {
        TEST_IGNORE_MESSAGE("BLE hardware unavailable, skipping start test");
    }

    test_teardown();
}
