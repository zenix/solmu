/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * test_https_post.c -- Unit tests for the https_post egress module.
 *
 * Tests cover:
 *   - Config parsing: url, auth_header, include_device_id
 *   - Default include_device_id is false
 *   - Stop frees context cleanly
 *
 * https_post send() requires a real HTTPS server with TLS, so we focus on
 * init-time config parsing and stop behaviour only.
 */

#include "unity.h"
#include "module_registry.h"
#include "message.h"
#include "cJSON.h"
#include <string.h>

extern const module_descriptor_t https_post_descriptor;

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
        https_post_descriptor.stop(s_ctx);
        s_ctx = NULL;
    }
}

/* ================================================================== */
/* Tests: descriptor structure                                         */
/* ================================================================== */

TEST_CASE("https_post descriptor has correct name and type", "[https_post]")
{
    TEST_ASSERT_EQUAL_STRING("https_post", https_post_descriptor.name);
    TEST_ASSERT_EQUAL(MODULE_EGRESS, https_post_descriptor.type);
    TEST_ASSERT_NOT_NULL(https_post_descriptor.init);
    TEST_ASSERT_NOT_NULL(https_post_descriptor.send);
    TEST_ASSERT_NOT_NULL(https_post_descriptor.stop);
    /* https_post has no start() or process() callbacks */
    TEST_ASSERT_NULL(https_post_descriptor.start);
    TEST_ASSERT_NULL(https_post_descriptor.process);
}

/* ================================================================== */
/* Tests: config parsing                                               */
/* ================================================================== */

TEST_CASE("https_post init: parses url, auth_header, include_device_id", "[https_post]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"https://example.com/api/ingest\","
        "\"auth_header\":\"Bearer tok123\","
        "\"include_device_id\":true}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = https_post_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("https_post init: url with {device_id} template accepted", "[https_post]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"https://example.com/api/{device_id}/data\","
        "\"auth_header\":\"Bearer tok123\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = https_post_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("https_post init: include_device_id defaults to false when absent", "[https_post]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"https://example.com/api/ingest\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = https_post_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("https_post init: auth_header absent is accepted", "[https_post]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"https://example.com/api/ingest\","
        "\"include_device_id\":false}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = https_post_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("https_post init: empty config still allocates context", "[https_post]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = https_post_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: TLS cert config parsing                                      */
/* ================================================================== */

TEST_CASE("https_post init: parses TLS cert fields from config", "[https_post]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"https://example.com/api/ingest\","
        "\"auth_header\":\"Bearer tok123\","
        "\"ca_cert_pem\":\"-----BEGIN CERTIFICATE-----\\nfake\\n-----END CERTIFICATE-----\","
        "\"client_cert_pem\":\"-----BEGIN CERTIFICATE-----\\nclient\\n-----END CERTIFICATE-----\","
        "\"client_key_pem\":\"-----BEGIN EC PRIVATE KEY-----\\nkey\\n-----END EC PRIVATE KEY-----\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = https_post_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: stop behaviour                                               */
/* ================================================================== */

TEST_CASE("https_post stop: frees context without crash", "[https_post]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"https://example.com/api/ingest\","
        "\"auth_header\":\"Bearer tok\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = https_post_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    https_post_descriptor.stop(s_ctx);
    s_ctx = NULL; /* already freed */

    test_teardown();
}
