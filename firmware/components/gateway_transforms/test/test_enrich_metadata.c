/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* enrich_metadata transform tests. */
#include "unity.h"
#include "message.h"
#include "module_registry.h"
#include "gateway_transforms.h"
#include "cJSON.h"
#include <string.h>

extern const module_descriptor_t enrich_metadata_descriptor;

static void *s_ctx;
static const module_descriptor_t *s_desc;

/* Setup with defaults: device_id=true, timestamp=true, tags=false, topic=false */
static void enrich_setup_defaults(void)
{
    msg_pool_init();
    s_desc = &enrich_metadata_descriptor;
    TEST_ASSERT_NOT_NULL(s_desc);
    cJSON *config = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);
}

/* Setup with all fields enabled */
static void enrich_setup_all(void)
{
    msg_pool_init();
    s_desc = &enrich_metadata_descriptor;
    TEST_ASSERT_NOT_NULL(s_desc);
    cJSON *config = cJSON_Parse(
        "{\"device_id\":true,\"tags\":true,\"timestamp\":true,\"topic\":true}");
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);
}

/* Setup with everything disabled */
static void enrich_setup_none(void)
{
    msg_pool_init();
    s_desc = &enrich_metadata_descriptor;
    TEST_ASSERT_NOT_NULL(s_desc);
    cJSON *config = cJSON_Parse(
        "{\"device_id\":false,\"tags\":false,\"timestamp\":false,\"topic\":false}");
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);
}

static void enrich_teardown(void)
{
    if (s_desc && s_desc->stop && s_ctx) {
        s_desc->stop(s_ctx);
        s_ctx = NULL;
    }
}

TEST_CASE("enrich_metadata adds device_id and timestamp by default", "[enrich_metadata]")
{
    enrich_setup_defaults();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    const char *payload = "{\"value\":100}";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;
    strncpy(msg->device_id, "sensor-01", sizeof(msg->device_id) - 1);
    msg->timestamp_ms = 1234567;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));
    msg->payload[msg->payload_len] = '\0';

    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);

    /* Original field preserved */
    cJSON *value = cJSON_GetObjectItem(out, "value");
    TEST_ASSERT_NOT_NULL(value);
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 100.0, value->valuedouble);

    /* device_id added */
    cJSON *dev = cJSON_GetObjectItem(out, "device_id");
    TEST_ASSERT_NOT_NULL(dev);
    TEST_ASSERT_TRUE(cJSON_IsString(dev));
    TEST_ASSERT_EQUAL_STRING("sensor-01", dev->valuestring);

    /* timestamp_ms added */
    cJSON *ts = cJSON_GetObjectItem(out, "timestamp_ms");
    TEST_ASSERT_NOT_NULL(ts);
    TEST_ASSERT_TRUE(cJSON_IsNumber(ts));
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 1234567.0, ts->valuedouble);

    /* topic should NOT be added (default false) */
    TEST_ASSERT_NULL(cJSON_GetObjectItem(out, "topic"));

    /* tags should NOT be added (default false) */
    TEST_ASSERT_NULL(cJSON_GetObjectItem(out, "tags"));

    cJSON_Delete(out);
    msg_pool_free(msg);
    enrich_teardown();
}

TEST_CASE("enrich_metadata adds topic when enabled", "[enrich_metadata]")
{
    enrich_setup_all();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    const char *payload = "{\"v\":1}";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;
    strncpy(msg->device_id, "dev-02", sizeof(msg->device_id) - 1);
    strncpy(msg->topic, "sensors/temp", sizeof(msg->topic) - 1);
    msg->timestamp_ms = 9999;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));
    msg->payload[msg->payload_len] = '\0';

    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);

    cJSON *topic = cJSON_GetObjectItem(out, "topic");
    TEST_ASSERT_NOT_NULL(topic);
    TEST_ASSERT_TRUE(cJSON_IsString(topic));
    TEST_ASSERT_EQUAL_STRING("sensors/temp", topic->valuestring);

    cJSON_Delete(out);
    msg_pool_free(msg);
    enrich_teardown();
}

TEST_CASE("enrich_metadata adds nothing when all disabled", "[enrich_metadata]")
{
    enrich_setup_none();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    const char *payload = "{\"x\":5}";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;
    strncpy(msg->device_id, "dev-99", sizeof(msg->device_id) - 1);
    strncpy(msg->topic, "t/1", sizeof(msg->topic) - 1);
    msg->timestamp_ms = 42;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));
    msg->payload[msg->payload_len] = '\0';

    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);

    /* Only original field should remain */
    cJSON *x = cJSON_GetObjectItem(out, "x");
    TEST_ASSERT_NOT_NULL(x);
    TEST_ASSERT_NULL(cJSON_GetObjectItem(out, "device_id"));
    TEST_ASSERT_NULL(cJSON_GetObjectItem(out, "timestamp_ms"));
    TEST_ASSERT_NULL(cJSON_GetObjectItem(out, "topic"));
    TEST_ASSERT_NULL(cJSON_GetObjectItem(out, "tags"));

    cJSON_Delete(out);
    msg_pool_free(msg);
    enrich_teardown();
}

TEST_CASE("enrich_metadata skips device_id when device_id is empty", "[enrich_metadata]")
{
    enrich_setup_defaults();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    const char *payload = "{\"val\":7}";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;
    msg->device_id[0] = '\0';  /* empty device_id */
    msg->timestamp_ms = 100;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));
    msg->payload[msg->payload_len] = '\0';

    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);

    /* device_id should NOT be added because msg->device_id is empty */
    TEST_ASSERT_NULL(cJSON_GetObjectItem(out, "device_id"));

    /* timestamp should still be present */
    cJSON *ts = cJSON_GetObjectItem(out, "timestamp_ms");
    TEST_ASSERT_NOT_NULL(ts);

    cJSON_Delete(out);
    msg_pool_free(msg);
    enrich_teardown();
}

TEST_CASE("enrich_metadata wraps non-JSON payload", "[enrich_metadata]")
{
    enrich_setup_defaults();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    /* Non-JSON payload should be wrapped as {"data":"...",...} */
    const char *payload = "raw binary stuff";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;
    strncpy(msg->device_id, "dev-03", sizeof(msg->device_id) - 1);
    msg->timestamp_ms = 555;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));
    msg->payload[msg->payload_len] = '\0';

    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);

    /* Original payload wrapped as "data" */
    cJSON *data = cJSON_GetObjectItem(out, "data");
    TEST_ASSERT_NOT_NULL(data);
    TEST_ASSERT_TRUE(cJSON_IsString(data));
    TEST_ASSERT_EQUAL_STRING("raw binary stuff", data->valuestring);

    /* Metadata still enriched */
    cJSON *dev = cJSON_GetObjectItem(out, "device_id");
    TEST_ASSERT_NOT_NULL(dev);
    TEST_ASSERT_EQUAL_STRING("dev-03", dev->valuestring);

    cJSON_Delete(out);
    msg_pool_free(msg);
    enrich_teardown();
}
