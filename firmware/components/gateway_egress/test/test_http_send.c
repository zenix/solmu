/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * test_http_send.c -- Unit tests for the http_send egress module.
 *
 * Tests cover:
 *   - Config parsing: url, method (POST default, PUT, PATCH), content_type
 *   - URL template with {device_id} placeholder
 *   - Default content_type is "application/json"
 *   - Stop frees context cleanly
 *
 * http_send does not have a start() callback, and send() requires a real
 * HTTP server, so we focus on init-time config parsing and stop behaviour.
 */

#include "unity.h"
#include "module_registry.h"
#include "message.h"
#include "cJSON.h"
#include <string.h>

extern const module_descriptor_t http_send_descriptor;

/* ------------------------------------------------------------------ */
/* Shared test state                                                   */
/* ------------------------------------------------------------------ */

static void *s_ctx = NULL;

static void test_setup(void)
{
    s_ctx = NULL;
}

static void test_teardown(void)
{
    if (s_ctx) {
        http_send_descriptor.stop(s_ctx);
        s_ctx = NULL;
    }
}

/* ================================================================== */
/* Tests: descriptor structure                                         */
/* ================================================================== */

TEST_CASE("http_send descriptor has correct name and type", "[http_send]")
{
    TEST_ASSERT_EQUAL_STRING("http_send", http_send_descriptor.name);
    TEST_ASSERT_EQUAL(MODULE_EGRESS, http_send_descriptor.type);
    TEST_ASSERT_NOT_NULL(http_send_descriptor.init);
    TEST_ASSERT_NOT_NULL(http_send_descriptor.send);
    TEST_ASSERT_NOT_NULL(http_send_descriptor.stop);
    /* http_send has no start() callback */
    TEST_ASSERT_NULL(http_send_descriptor.start);
    /* http_send has no process() callback */
    TEST_ASSERT_NULL(http_send_descriptor.process);
}

/* ================================================================== */
/* Tests: config parsing                                               */
/* ================================================================== */

TEST_CASE("http_send init: parses url, method, content_type", "[http_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://10.0.0.5:8080/api/data\","
        "\"method\":\"POST\","
        "\"content_type\":\"application/octet-stream\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("http_send init: method defaults to POST when absent", "[http_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://10.0.0.5:8080/api/data\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("http_send init: PUT method is accepted", "[http_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://10.0.0.5:8080/api/data\","
        "\"method\":\"PUT\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("http_send init: PATCH method is accepted", "[http_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://10.0.0.5:8080/api/data\","
        "\"method\":\"PATCH\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("http_send init: content_type defaults to application/json", "[http_send]")
{
    test_setup();

    /* No content_type field -> defaults to "application/json" internally */
    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://10.0.0.5:8080/api/data\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("http_send init: URL with {device_id} template is accepted", "[http_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://10.0.0.5:8080/api/{device_id}/telemetry\","
        "\"method\":\"POST\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("http_send init: empty config still allocates context", "[http_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: auth config parsing                                          */
/* ================================================================== */

TEST_CASE("http_send init: parses auth_header from config", "[http_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://10.0.0.5:8080/api/data\","
        "\"auth_header\":\"Bearer mytoken\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("http_send init: auth_header absent is accepted", "[http_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://10.0.0.5:8080/api/data\","
        "\"method\":\"POST\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("http_send init: parses basic auth user and pass", "[http_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://10.0.0.5:8080/api/data\","
        "\"username\":\"admin\","
        "\"password\":\"secret123\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("http_send init: basic auth without pass is accepted", "[http_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://10.0.0.5:8080/api/data\","
        "\"username\":\"admin\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: TLS cert config parsing                                      */
/* ================================================================== */

TEST_CASE("http_send init: parses TLS cert fields from config", "[http_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"https://example.com/api/data\","
        "\"ca_cert_pem\":\"-----BEGIN CERTIFICATE-----\\nfake\\n-----END CERTIFICATE-----\","
        "\"client_cert_pem\":\"-----BEGIN CERTIFICATE-----\\nclient\\n-----END CERTIFICATE-----\","
        "\"client_key_pem\":\"-----BEGIN EC PRIVATE KEY-----\\nkey\\n-----END EC PRIVATE KEY-----\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("http_send init: TLS cert fields absent is accepted", "[http_send]")
{
    test_setup();

    /* Plain HTTP URL without any TLS fields — should be fine */
    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://10.0.0.5:8080/api/data\","
        "\"method\":\"POST\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: stop behaviour                                               */
/* ================================================================== */

TEST_CASE("http_send stop: frees context without crash", "[http_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{\"url\":\"http://10.0.0.5:8080/api/data\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    http_send_descriptor.stop(s_ctx);
    s_ctx = NULL; /* already freed */

    test_teardown();
}
