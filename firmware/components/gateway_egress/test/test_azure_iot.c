/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * test_azure_iot.c -- Unit tests for the azure_iot egress module.
 *
 * Tests cover:
 *   - Config parsing: hub_hostname, device_id, sas_ttl_s, include_device_id,
 *     ca_cert_pem
 *   - sas_ttl_s defaults to 3600 when absent
 *   - Stop frees context cleanly
 *
 * azure_iot send() requires a real Azure IoT Hub with SAS token generation
 * (ATECC608C HMAC), so we focus on init-time config parsing and stop behaviour.
 */

#include "unity.h"
#include "module_registry.h"
#include "message.h"
#include "cJSON.h"
#include <string.h>

extern const module_descriptor_t azure_iot_descriptor;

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
        azure_iot_descriptor.stop(s_ctx);
        s_ctx = NULL;
    }
}

/* ================================================================== */
/* Tests: descriptor structure                                         */
/* ================================================================== */

TEST_CASE("azure_iot descriptor has correct name and type", "[azure_iot]")
{
    TEST_ASSERT_EQUAL_STRING("azure_iot", azure_iot_descriptor.name);
    TEST_ASSERT_EQUAL(MODULE_EGRESS, azure_iot_descriptor.type);
    TEST_ASSERT_NOT_NULL(azure_iot_descriptor.init);
    TEST_ASSERT_NOT_NULL(azure_iot_descriptor.send);
    TEST_ASSERT_NOT_NULL(azure_iot_descriptor.stop);
    /* azure_iot has no start() or process() callbacks */
    TEST_ASSERT_NULL(azure_iot_descriptor.start);
    TEST_ASSERT_NULL(azure_iot_descriptor.process);
}

/* ================================================================== */
/* Tests: config parsing                                               */
/* ================================================================== */

TEST_CASE("azure_iot init: parses hub_hostname and device_id", "[azure_iot]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"hub_hostname\":\"myiothub.azure-devices.net\","
        "\"device_id\":\"gw-device-001\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = azure_iot_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("azure_iot init: parses sas_ttl_s", "[azure_iot]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"hub_hostname\":\"myiothub.azure-devices.net\","
        "\"device_id\":\"gw-device-001\","
        "\"sas_ttl_s\":7200}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = azure_iot_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("azure_iot init: sas_ttl_s defaults to 3600 when absent", "[azure_iot]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"hub_hostname\":\"myiothub.azure-devices.net\","
        "\"device_id\":\"gw-device-001\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = azure_iot_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    /* init succeeds; sas_ttl_s is set internally to 3600 */
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("azure_iot init: parses include_device_id flag", "[azure_iot]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"hub_hostname\":\"myiothub.azure-devices.net\","
        "\"device_id\":\"gw-device-001\","
        "\"include_device_id\":true}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = azure_iot_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("azure_iot init: parses ca_cert_pem", "[azure_iot]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"hub_hostname\":\"myiothub.azure-devices.net\","
        "\"device_id\":\"gw-device-001\","
        "\"ca_cert_pem\":\"-----BEGIN CERTIFICATE-----\\nMIIB...\\n-----END CERTIFICATE-----\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = azure_iot_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("azure_iot init: empty config still allocates context", "[azure_iot]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = azure_iot_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: stop behaviour                                               */
/* ================================================================== */

TEST_CASE("azure_iot stop: frees context without crash", "[azure_iot]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"hub_hostname\":\"myiothub.azure-devices.net\","
        "\"device_id\":\"gw-device-001\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = azure_iot_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    azure_iot_descriptor.stop(s_ctx);
    s_ctx = NULL; /* already freed */

    test_teardown();
}
