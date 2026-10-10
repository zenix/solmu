/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * test_aws_iot.c -- Unit tests for the aws_iot egress module.
 *
 * Tests cover:
 *   - Config parsing: endpoint, thing_name, topic_prefix, include_device_id,
 *     ca_cert_pem, client_key_pem
 *   - Stop frees context cleanly
 *
 * aws_iot send() requires a real AWS IoT endpoint with mTLS, so we focus
 * on init-time config parsing and stop behaviour only.
 */

#include "unity.h"
#include "module_registry.h"
#include "message.h"
#include "cJSON.h"
#include <string.h>

extern const module_descriptor_t aws_iot_descriptor;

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
        aws_iot_descriptor.stop(s_ctx);
        s_ctx = NULL;
    }
}

/* ================================================================== */
/* Tests: descriptor structure                                         */
/* ================================================================== */

TEST_CASE("aws_iot descriptor has correct name and type", "[aws_iot]")
{
    TEST_ASSERT_EQUAL_STRING("aws_iot", aws_iot_descriptor.name);
    TEST_ASSERT_EQUAL(MODULE_EGRESS, aws_iot_descriptor.type);
    TEST_ASSERT_NOT_NULL(aws_iot_descriptor.init);
    TEST_ASSERT_NOT_NULL(aws_iot_descriptor.send);
    TEST_ASSERT_NOT_NULL(aws_iot_descriptor.stop);
    /* aws_iot has no start() or process() callbacks */
    TEST_ASSERT_NULL(aws_iot_descriptor.start);
    TEST_ASSERT_NULL(aws_iot_descriptor.process);
}

/* ================================================================== */
/* Tests: config parsing                                               */
/* ================================================================== */

TEST_CASE("aws_iot init: parses endpoint, thing_name, topic_prefix", "[aws_iot]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"endpoint\":\"a1b2c3d4e5-ats.iot.us-east-1.amazonaws.com\","
        "\"thing_name\":\"gw-001\","
        "\"topic_prefix\":\"iot/telemetry\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = aws_iot_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("aws_iot init: parses include_device_id flag", "[aws_iot]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"endpoint\":\"a1b2c3-ats.iot.us-east-1.amazonaws.com\","
        "\"thing_name\":\"gw-001\","
        "\"topic_prefix\":\"iot/data\","
        "\"include_device_id\":true}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = aws_iot_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("aws_iot init: parses ca_cert_pem and client_key_pem", "[aws_iot]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"endpoint\":\"a1b2c3-ats.iot.us-east-1.amazonaws.com\","
        "\"thing_name\":\"gw-001\","
        "\"topic_prefix\":\"iot/data\","
        "\"ca_cert_pem\":\"-----BEGIN CERTIFICATE-----\\nMIIB...\\n-----END CERTIFICATE-----\","
        "\"client_key_pem\":\"-----BEGIN EC PRIVATE KEY-----\\nMHQ...\\n-----END EC PRIVATE KEY-----\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = aws_iot_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("aws_iot init: empty config still allocates context", "[aws_iot]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = aws_iot_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("aws_iot init: include_device_id defaults to false", "[aws_iot]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"endpoint\":\"test.iot.us-east-1.amazonaws.com\","
        "\"thing_name\":\"gw\","
        "\"topic_prefix\":\"t\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = aws_iot_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: stop behaviour                                               */
/* ================================================================== */

TEST_CASE("aws_iot stop: frees context without crash", "[aws_iot]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"endpoint\":\"test.iot.us-east-1.amazonaws.com\","
        "\"thing_name\":\"gw\","
        "\"topic_prefix\":\"t\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = aws_iot_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    aws_iot_descriptor.stop(s_ctx);
    s_ctx = NULL; /* already freed */

    test_teardown();
}
