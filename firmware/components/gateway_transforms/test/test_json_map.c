/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* json_map transform tests. */
#include "unity.h"
#include "message.h"
#include "module_registry.h"
#include "gateway_transforms.h"
#include "cJSON.h"
#include <string.h>

extern const module_descriptor_t json_map_descriptor;

static void *s_ctx;
static const module_descriptor_t *s_desc;

static void json_map_setup_rename(void)
{
    msg_pool_init();
    s_desc = &json_map_descriptor;
    TEST_ASSERT_NOT_NULL(s_desc);
    cJSON *config = cJSON_Parse(
        "{\"mappings\":["
        "{\"from\":\"temp_raw\",\"to\":\"temperature\"},"
        "{\"from\":\"hum_raw\",\"to\":\"humidity\"}"
        "]}");
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);
}

static void json_map_setup_drop(void)
{
    msg_pool_init();
    s_desc = &json_map_descriptor;
    TEST_ASSERT_NOT_NULL(s_desc);
    /* "to" is empty string -> field should be dropped */
    cJSON *config = cJSON_Parse(
        "{\"mappings\":["
        "{\"from\":\"debug\",\"to\":\"\"}"
        "]}");
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);
}

static void json_map_setup_drop_no_to(void)
{
    msg_pool_init();
    s_desc = &json_map_descriptor;
    TEST_ASSERT_NOT_NULL(s_desc);
    /* "to" key omitted entirely -> to[0] == '\0' -> field should be dropped */
    cJSON *config = cJSON_Parse(
        "{\"mappings\":["
        "{\"from\":\"secret\"}"
        "]}");
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);
}

static void json_map_teardown(void)
{
    if (s_desc && s_desc->stop && s_ctx) {
        s_desc->stop(s_ctx);
        s_ctx = NULL;
    }
}

TEST_CASE("json_map renames fields", "[json_map]")
{
    json_map_setup_rename();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);
    const char *payload = "{\"temp_raw\":22.5,\"hum_raw\":60}";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));
    msg->payload[msg->payload_len] = '\0';

    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);

    /* Original names should be gone */
    TEST_ASSERT_NULL(cJSON_GetObjectItem(out, "temp_raw"));
    TEST_ASSERT_NULL(cJSON_GetObjectItem(out, "hum_raw"));

    /* New names should exist with correct values */
    cJSON *temperature = cJSON_GetObjectItem(out, "temperature");
    TEST_ASSERT_NOT_NULL(temperature);
    TEST_ASSERT_TRUE(cJSON_IsNumber(temperature));
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 22.5, temperature->valuedouble);

    cJSON *humidity = cJSON_GetObjectItem(out, "humidity");
    TEST_ASSERT_NOT_NULL(humidity);
    TEST_ASSERT_TRUE(cJSON_IsNumber(humidity));
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 60.0, humidity->valuedouble);

    cJSON_Delete(out);
    msg_pool_free(msg);
    json_map_teardown();
}

TEST_CASE("json_map drops field when to is empty", "[json_map]")
{
    json_map_setup_drop();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);
    const char *payload = "{\"value\":42,\"debug\":\"trace info\"}";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));
    msg->payload[msg->payload_len] = '\0';

    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);

    /* "debug" field should have been removed */
    TEST_ASSERT_NULL(cJSON_GetObjectItem(out, "debug"));

    /* "value" should be untouched */
    cJSON *value = cJSON_GetObjectItem(out, "value");
    TEST_ASSERT_NOT_NULL(value);
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 42.0, value->valuedouble);

    cJSON_Delete(out);
    msg_pool_free(msg);
    json_map_teardown();
}

TEST_CASE("json_map drops field when to key is omitted", "[json_map]")
{
    json_map_setup_drop_no_to();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);
    const char *payload = "{\"secret\":\"abc123\",\"keep\":1}";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));
    msg->payload[msg->payload_len] = '\0';

    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);

    TEST_ASSERT_NULL(cJSON_GetObjectItem(out, "secret"));
    cJSON *keep = cJSON_GetObjectItem(out, "keep");
    TEST_ASSERT_NOT_NULL(keep);

    cJSON_Delete(out);
    msg_pool_free(msg);
    json_map_teardown();
}

TEST_CASE("json_map handles missing source field gracefully", "[json_map]")
{
    json_map_setup_rename();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);
    /* Payload has no matching fields -- should pass through unchanged */
    const char *payload = "{\"unrelated\":99}";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));
    msg->payload[msg->payload_len] = '\0';

    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);

    cJSON *unrelated = cJSON_GetObjectItem(out, "unrelated");
    TEST_ASSERT_NOT_NULL(unrelated);
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 99.0, unrelated->valuedouble);

    cJSON_Delete(out);
    msg_pool_free(msg);
    json_map_teardown();
}

TEST_CASE("json_map handles invalid JSON gracefully", "[json_map]")
{
    json_map_setup_rename();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);
    const char *payload = "not json at all";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;

    /* Should return ESP_OK and leave payload unchanged */
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));
    TEST_ASSERT_EQUAL(len, msg->payload_len);
    TEST_ASSERT_EQUAL_MEMORY(payload, msg->payload, len);

    msg_pool_free(msg);
    json_map_teardown();
}
