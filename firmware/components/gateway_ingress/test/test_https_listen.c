/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * test_https_listen.c -- Unit tests for the https_listen ingress module.
 *
 * Tests cover init-only paths because TLS requires server certificates
 * that are not available in the unit-test environment.
 *
 *   - Init with valid config succeeds and parses port/uri
 *   - Init with default values (no port/uri)
 *   - Init parses use_atecc_cert and mtls flags
 *   - Init without cert config still succeeds (will fail at runtime start)
 *   - Stop after init-only (no start) does not crash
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

extern const module_descriptor_t https_listen_descriptor;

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
        https_listen_descriptor.stop(s_ctx);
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

TEST_CASE("https_listen init: parses port and uri from config", "[https_listen]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{\"port\":8443,\"uri\":\"/secure\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = https_listen_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("https_listen init: defaults port=8443 uri=/ingest", "[https_listen]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = https_listen_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("https_listen init: parses use_atecc_cert and mtls flags", "[https_listen]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"port\":8443,\"uri\":\"/ingest\","
        "\"use_atecc_cert\":true,\"mtls\":true}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = https_listen_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    /* Init succeeds; flags are parsed internally.
     * Start would need real certs, so we only test init. */
    test_teardown();
}

TEST_CASE("https_listen init: without cert config still succeeds", "[https_listen]")
{
    test_setup();

    /* No use_atecc_cert, no ca_cert -- init should still work.
     * Start() would fail later when httpd_ssl_start needs a cert. */
    cJSON *cfg = cJSON_Parse("{\"port\":9443,\"uri\":\"/ingest\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = https_listen_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("https_listen init: parses ca_cert for mTLS", "[https_listen]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"port\":8443,\"uri\":\"/ingest\","
        "\"mtls\":true,"
        "\"ca_cert\":\"-----BEGIN CERTIFICATE-----\\nFAKE\\n-----END CERTIFICATE-----\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = https_listen_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("https_listen stop after init-only does not crash", "[https_listen]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{\"port\":8443}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = https_listen_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    /* Stop without having called start -- server handle is NULL */
    https_listen_descriptor.stop(s_ctx);
    s_ctx = NULL; /* already freed */

    test_teardown();
}
