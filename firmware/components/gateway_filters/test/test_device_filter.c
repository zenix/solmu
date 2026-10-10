/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* device_filter tests. */
#include "unity.h"
#include "message.h"
#include "module_registry.h"
#include "device_registry.h"
#include "gateway_filters.h"
#include "cJSON.h"
#include <string.h>

static void *s_ctx;
static const module_descriptor_t *s_desc;

/* ---- helpers ----------------------------------------------------------- */

static message_envelope_t *make_msg_device(const char *device_id, uint8_t flags)
{
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);
    strncpy(msg->device_id, device_id, sizeof(msg->device_id) - 1);
    strncpy(msg->topic, "sensors/temp", sizeof(msg->topic) - 1);
    msg->device_flags = flags;
    const char *payload = "{\"temp\":22}";
    memcpy(msg->payload, payload, strlen(payload));
    msg->payload_len = (uint16_t)strlen(payload);
    return msg;
}

/* ---- setup / teardown -------------------------------------------------- */

static void device_filter_setup(const char *config_json)
{
    msg_pool_init();
    gateway_filters_register_modules();
    s_desc = module_registry_find("device_filter", MODULE_FILTER);
    TEST_ASSERT_NOT_NULL(s_desc);

    cJSON *config = cJSON_Parse(config_json);
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);
}

static void device_filter_teardown(void)
{
    if (s_desc && s_desc->stop && s_ctx) {
        s_desc->stop(s_ctx);
        s_ctx = NULL;
    }
}

/* ---- tests: whitelist -------------------------------------------------- */

TEST_CASE("device_filter no restrictions passes all", "[device_filter]")
{
    device_filter_setup("{}");

    message_envelope_t *msg = make_msg_device("any-device", 0);
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    device_filter_teardown();
}

TEST_CASE("device_filter whitelist passes listed device", "[device_filter]")
{
    device_filter_setup("{\"device_ids\":[\"sensor-01\",\"sensor-02\"]}");

    message_envelope_t *msg = make_msg_device("sensor-01", 0);
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    device_filter_teardown();
}

TEST_CASE("device_filter whitelist rejects unlisted device", "[device_filter]")
{
    device_filter_setup("{\"device_ids\":[\"sensor-01\",\"sensor-02\"]}");

    message_envelope_t *msg = make_msg_device("sensor-99", 0);
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);

    device_filter_teardown();
}

TEST_CASE("device_filter whitelist second listed device passes", "[device_filter]")
{
    device_filter_setup("{\"device_ids\":[\"sensor-01\",\"sensor-02\",\"sensor-03\"]}");

    message_envelope_t *msg = make_msg_device("sensor-02", 0);
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    device_filter_teardown();
}

TEST_CASE("device_filter empty whitelist passes all", "[device_filter]")
{
    device_filter_setup("{\"device_ids\":[]}");

    message_envelope_t *msg = make_msg_device("any-device", 0);
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    device_filter_teardown();
}

/* ---- tests: authentication requirement --------------------------------- */

TEST_CASE("device_filter require_authenticated rejects unauthenticated", "[device_filter]")
{
    device_filter_setup("{\"require_authenticated\":true}");

    message_envelope_t *msg = make_msg_device("sensor-01", 0);
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);

    device_filter_teardown();
}

TEST_CASE("device_filter require_authenticated passes authenticated", "[device_filter]")
{
    device_filter_setup("{\"require_authenticated\":true}");

    message_envelope_t *msg = make_msg_device("sensor-01", DEV_FLAG_AUTHENTICATED);
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    device_filter_teardown();
}

TEST_CASE("device_filter no auth required passes unauthenticated", "[device_filter]")
{
    device_filter_setup("{\"require_authenticated\":false}");

    message_envelope_t *msg = make_msg_device("sensor-01", 0);
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    device_filter_teardown();
}

/* ---- tests: combined whitelist + authentication -------------------------*/

TEST_CASE("device_filter auth check runs before whitelist", "[device_filter]")
{
    /* Device is in whitelist but not authenticated */
    device_filter_setup("{\"device_ids\":[\"sensor-01\"],\"require_authenticated\":true}");

    message_envelope_t *msg = make_msg_device("sensor-01", 0);
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);

    device_filter_teardown();
}

TEST_CASE("device_filter auth and whitelist both satisfied passes", "[device_filter]")
{
    device_filter_setup("{\"device_ids\":[\"sensor-01\"],\"require_authenticated\":true}");

    message_envelope_t *msg = make_msg_device("sensor-01", DEV_FLAG_AUTHENTICATED);
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    device_filter_teardown();
}

/* ---- tests: tag matching ----------------------------------------------- */

TEST_CASE("device_filter tag match passes when tag present", "[device_filter]")
{
    /* Register a device with tags in the device registry */
    device_registry_init();
    cJSON *devices = cJSON_Parse(
        "[{\"id\":\"sensor-01\",\"tags\":{\"location\":\"lab\"}}]");
    TEST_ASSERT_NOT_NULL(devices);
    TEST_ASSERT_EQUAL(ESP_OK, device_registry_load_from_json(devices));
    cJSON_Delete(devices);

    device_filter_setup("{\"tag_key\":\"location\",\"tag_value\":\"lab\"}");

    message_envelope_t *msg = make_msg_device("sensor-01", 0);
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    device_filter_teardown();
    device_registry_clear();
}

TEST_CASE("device_filter tag match rejects wrong tag value", "[device_filter]")
{
    device_registry_init();
    cJSON *devices = cJSON_Parse(
        "[{\"id\":\"sensor-01\",\"tags\":{\"location\":\"office\"}}]");
    TEST_ASSERT_NOT_NULL(devices);
    TEST_ASSERT_EQUAL(ESP_OK, device_registry_load_from_json(devices));
    cJSON_Delete(devices);

    device_filter_setup("{\"tag_key\":\"location\",\"tag_value\":\"lab\"}");

    message_envelope_t *msg = make_msg_device("sensor-01", 0);
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);

    device_filter_teardown();
    device_registry_clear();
}

TEST_CASE("device_filter tag key only checks presence", "[device_filter]")
{
    device_registry_init();
    cJSON *devices = cJSON_Parse(
        "[{\"id\":\"sensor-01\",\"tags\":{\"location\":\"anywhere\"}}]");
    TEST_ASSERT_NOT_NULL(devices);
    TEST_ASSERT_EQUAL(ESP_OK, device_registry_load_from_json(devices));
    cJSON_Delete(devices);

    /* Only tag_key specified, no tag_value -- just checks key exists */
    device_filter_setup("{\"tag_key\":\"location\"}");

    message_envelope_t *msg = make_msg_device("sensor-01", 0);
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    device_filter_teardown();
    device_registry_clear();
}

TEST_CASE("device_filter tag key missing rejects", "[device_filter]")
{
    device_registry_init();
    cJSON *devices = cJSON_Parse(
        "[{\"id\":\"sensor-01\",\"tags\":{\"type\":\"thermal\"}}]");
    TEST_ASSERT_NOT_NULL(devices);
    TEST_ASSERT_EQUAL(ESP_OK, device_registry_load_from_json(devices));
    cJSON_Delete(devices);

    /* Looking for "location" key but device only has "type" */
    device_filter_setup("{\"tag_key\":\"location\",\"tag_value\":\"lab\"}");

    message_envelope_t *msg = make_msg_device("sensor-01", 0);
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);

    device_filter_teardown();
    device_registry_clear();
}

TEST_CASE("device_filter max 8 device IDs in whitelist", "[device_filter]")
{
    /* Provide more than 8 IDs -- only first 8 should be stored */
    device_filter_setup(
        "{\"device_ids\":[\"d0\",\"d1\",\"d2\",\"d3\","
        "\"d4\",\"d5\",\"d6\",\"d7\",\"d8\",\"d9\"]}");

    /* d7 (index 7, last accepted) should pass */
    message_envelope_t *msg1 = make_msg_device("d7", 0);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg1));
    msg_pool_free(msg1);

    /* d8 (index 8, beyond limit) should be rejected */
    message_envelope_t *msg2 = make_msg_device("d8", 0);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, s_desc->process(s_ctx, msg2));
    msg_pool_free(msg2);

    device_filter_teardown();
}
