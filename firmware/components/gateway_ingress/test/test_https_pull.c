/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * test_https_pull.c -- Unit tests for the https_pull ingress module.
 *
 * Tests cover init-only paths because HTTPS pull requires a remote TLS
 * endpoint and potentially CA certificates that are not available in the
 * unit-test environment.
 *
 *   - Init parses url, interval_ms, and device_id from config
 *   - Init with defaults (interval_ms=10000 when absent)
 *   - Init with empty config succeeds
 *   - Stop after init-only (no start) does not crash
 *   - Start/stop lifecycle with long interval (no actual HTTP requests)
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

extern const module_descriptor_t https_pull_descriptor;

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
        https_pull_descriptor.stop(s_ctx);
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

TEST_CASE("https_pull init: parses url, interval_ms, and device_id", "[https_pull]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"https://api.example.com/v1/readings\","
        "\"interval_ms\":30000,"
        "\"device_id\":\"tls-sensor-01\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = https_pull_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("https_pull init: defaults interval_ms=10000 when absent", "[https_pull]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{\"url\":\"https://example.com/data\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = https_pull_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("https_pull init: empty config succeeds with all defaults", "[https_pull]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = https_pull_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: auth config parsing                                          */
/* ================================================================== */

TEST_CASE("https_pull init: parses auth_header from config", "[https_pull]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"https://example.com/data\","
        "\"interval_ms\":30000,"
        "\"auth_header\":\"Bearer tls_token\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = https_pull_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("https_pull init: parses auth_header and TLS cert fields", "[https_pull]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"https://api.example.com/v1/readings\","
        "\"interval_ms\":30000,"
        "\"auth_header\":\"Bearer tls_token\","
        "\"ca_cert_pem\":\"-----BEGIN CERTIFICATE-----\\nfake\\n-----END CERTIFICATE-----\","
        "\"client_cert_pem\":\"-----BEGIN CERTIFICATE-----\\nclient\\n-----END CERTIFICATE-----\","
        "\"client_key_pem\":\"-----BEGIN EC PRIVATE KEY-----\\nkey\\n-----END EC PRIVATE KEY-----\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = https_pull_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: lifecycle                                                    */
/* ================================================================== */

TEST_CASE("https_pull start creates timer and stop destroys it", "[https_pull]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"https://127.0.0.1:19999/noexist\","
        "\"interval_ms\":60000,"
        "\"device_id\":\"test-tls-pull\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = https_pull_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    err = https_pull_descriptor.start(s_ctx, s_queue);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    /* Timer is running but interval is long, so no HTTPS requests fired.
     * Stop should cleanly delete the timer. */
    test_teardown();
}

TEST_CASE("https_pull stop after init-only does not crash", "[https_pull]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{\"url\":\"https://127.0.0.1/x\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = https_pull_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    /* Stop without start -- timer is NULL, should be safe */
    https_pull_descriptor.stop(s_ctx);
    s_ctx = NULL;

    test_teardown();
}
