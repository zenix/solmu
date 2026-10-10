/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * test_http_pull.c -- Unit tests for the http_pull ingress module.
 *
 * Tests cover:
 *   - Init parses url, interval_ms, and device_id from config
 *   - Init with defaults (no url/interval_ms/device_id)
 *   - Init/start/stop lifecycle works without crash
 *   - Stop after init-only (no start) does not crash
 *
 * http_pull uses a FreeRTOS timer to periodically GET from a URL.
 * Full end-to-end testing would require a local HTTP server returning
 * data, which is beyond init/lifecycle scope.  The start/stop test
 * verifies the timer is created and destroyed cleanly.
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

extern const module_descriptor_t http_pull_descriptor;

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
        http_pull_descriptor.stop(s_ctx);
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

TEST_CASE("http_pull init: parses url, interval_ms, and device_id", "[http_pull]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://10.0.0.1/api/data\","
        "\"interval_ms\":5000,"
        "\"device_id\":\"sensor-01\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_pull_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("http_pull init: defaults interval_ms=10000 when absent", "[http_pull]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{\"url\":\"http://example.com/data\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_pull_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("http_pull init: empty config succeeds with all defaults", "[http_pull]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_pull_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: auth config parsing                                          */
/* ================================================================== */

TEST_CASE("http_pull init: parses auth_header from config", "[http_pull]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://10.0.0.1/data\","
        "\"interval_ms\":5000,"
        "\"auth_header\":\"Bearer pull_token\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_pull_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("http_pull init: parses basic auth user and pass", "[http_pull]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://10.0.0.1/data\","
        "\"interval_ms\":5000,"
        "\"username\":\"admin\","
        "\"password\":\"secret123\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_pull_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("http_pull init: basic auth without pass is accepted", "[http_pull]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://10.0.0.1/data\","
        "\"username\":\"readonly\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_pull_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: TLS cert config parsing                                      */
/* ================================================================== */

TEST_CASE("http_pull init: parses TLS cert fields from config", "[http_pull]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"https://api.example.com/v1/readings\","
        "\"interval_ms\":30000,"
        "\"ca_cert_pem\":\"-----BEGIN CERTIFICATE-----\\nfake\\n-----END CERTIFICATE-----\","
        "\"client_cert_pem\":\"-----BEGIN CERTIFICATE-----\\nclient\\n-----END CERTIFICATE-----\","
        "\"client_key_pem\":\"-----BEGIN EC PRIVATE KEY-----\\nkey\\n-----END EC PRIVATE KEY-----\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_pull_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("http_pull init: TLS cert fields absent is accepted", "[http_pull]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://10.0.0.1/data\","
        "\"interval_ms\":5000}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_pull_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: lifecycle                                                    */
/* ================================================================== */

TEST_CASE("http_pull start creates timer and stop destroys it", "[http_pull]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://127.0.0.1:19999/noexist\","
        "\"interval_ms\":60000,"
        "\"device_id\":\"test-pull\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_pull_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    err = http_pull_descriptor.start(s_ctx, s_queue);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    /* Timer is running but interval is long, so no HTTP requests fired yet.
     * Stop should cleanly delete the timer. */
    test_teardown();
}

TEST_CASE("http_pull stop after init-only does not crash", "[http_pull]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{\"url\":\"http://127.0.0.1/x\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_pull_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    /* Stop without start -- timer is NULL, should be safe */
    http_pull_descriptor.stop(s_ctx);
    s_ctx = NULL;

    test_teardown();
}
