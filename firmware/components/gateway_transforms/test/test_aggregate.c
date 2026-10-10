/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* aggregate transform tests. */
#include "unity.h"
#include "message.h"
#include "module_registry.h"
#include "gateway_transforms.h"
#include "cJSON.h"
#include <string.h>

extern const module_descriptor_t aggregate_descriptor;

static void *s_ctx;
static const module_descriptor_t *s_desc;

static void aggregate_setup_count3(void)
{
    msg_pool_init();
    s_desc = &aggregate_descriptor;
    TEST_ASSERT_NOT_NULL(s_desc);
    cJSON *config = cJSON_Parse("{\"field\":\"temp\",\"window_count\":3}");
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);
}

static void aggregate_setup_default_window(void)
{
    msg_pool_init();
    s_desc = &aggregate_descriptor;
    TEST_ASSERT_NOT_NULL(s_desc);
    /* Both window_count and window_ms omitted -> defaults to window_count=10 */
    cJSON *config = cJSON_Parse("{\"field\":\"val\"}");
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);
}

static void aggregate_teardown(void)
{
    if (s_desc && s_desc->stop && s_ctx) {
        s_desc->stop(s_ctx);
        s_ctx = NULL;
    }
}

/* Helper: set payload to a JSON string with "temp" field */
static void set_temp_payload(message_envelope_t *msg, double temp)
{
    char buf[64];
    snprintf(buf, sizeof(buf), "{\"temp\":%.1f}", temp);
    size_t len = strlen(buf);
    memcpy(msg->payload, buf, len);
    msg->payload_len = (uint16_t)len;
}

TEST_CASE("aggregate accumulates then emits at window_count", "[aggregate]")
{
    aggregate_setup_count3();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    /* Message 1: should accumulate, return NOT_FOUND (suppress) */
    set_temp_payload(msg, 10.0);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, s_desc->process(s_ctx, msg));

    /* Message 2: still accumulating */
    set_temp_payload(msg, 20.0);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, s_desc->process(s_ctx, msg));

    /* Message 3: window complete, should emit aggregate */
    set_temp_payload(msg, 30.0);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));

    msg->payload[msg->payload_len] = '\0';
    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);

    /* avg = (10 + 20 + 30) / 3 = 20 */
    cJSON *avg = cJSON_GetObjectItem(out, "avg");
    TEST_ASSERT_NOT_NULL(avg);
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 20.0, avg->valuedouble);

    /* min = 10 */
    cJSON *min_val = cJSON_GetObjectItem(out, "min");
    TEST_ASSERT_NOT_NULL(min_val);
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 10.0, min_val->valuedouble);

    /* max = 30 */
    cJSON *max_val = cJSON_GetObjectItem(out, "max");
    TEST_ASSERT_NOT_NULL(max_val);
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 30.0, max_val->valuedouble);

    /* count = 3 */
    cJSON *count = cJSON_GetObjectItem(out, "count");
    TEST_ASSERT_NOT_NULL(count);
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 3.0, count->valuedouble);

    cJSON_Delete(out);
    msg_pool_free(msg);
    aggregate_teardown();
}

TEST_CASE("aggregate resets after emit", "[aggregate]")
{
    aggregate_setup_count3();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    /* First window: 3 messages */
    set_temp_payload(msg, 10.0);
    s_desc->process(s_ctx, msg);
    set_temp_payload(msg, 20.0);
    s_desc->process(s_ctx, msg);
    set_temp_payload(msg, 30.0);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));

    /* After emit, state should be reset. Next message should accumulate again. */
    set_temp_payload(msg, 100.0);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, s_desc->process(s_ctx, msg));

    set_temp_payload(msg, 200.0);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, s_desc->process(s_ctx, msg));

    set_temp_payload(msg, 300.0);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));

    msg->payload[msg->payload_len] = '\0';
    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);

    /* Second window: avg = (100 + 200 + 300) / 3 = 200 */
    cJSON *avg = cJSON_GetObjectItem(out, "avg");
    TEST_ASSERT_NOT_NULL(avg);
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 200.0, avg->valuedouble);

    cJSON *min_val = cJSON_GetObjectItem(out, "min");
    TEST_ASSERT_NOT_NULL(min_val);
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 100.0, min_val->valuedouble);

    cJSON *max_val = cJSON_GetObjectItem(out, "max");
    TEST_ASSERT_NOT_NULL(max_val);
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 300.0, max_val->valuedouble);

    cJSON_Delete(out);
    msg_pool_free(msg);
    aggregate_teardown();
}

TEST_CASE("aggregate ignores payload with missing field", "[aggregate]")
{
    aggregate_setup_count3();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    /* Send a message without "temp" field -- should not count towards window */
    const char *payload = "{\"humidity\":50}";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, s_desc->process(s_ctx, msg));

    /* Now send 3 valid messages */
    set_temp_payload(msg, 5.0);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, s_desc->process(s_ctx, msg));
    set_temp_payload(msg, 15.0);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, s_desc->process(s_ctx, msg));
    set_temp_payload(msg, 25.0);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));

    msg->payload[msg->payload_len] = '\0';
    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);

    /* avg = (5 + 15 + 25) / 3 = 15 */
    cJSON *avg = cJSON_GetObjectItem(out, "avg");
    TEST_ASSERT_NOT_NULL(avg);
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 15.0, avg->valuedouble);

    cJSON_Delete(out);
    msg_pool_free(msg);
    aggregate_teardown();
}

TEST_CASE("aggregate handles non-JSON payload", "[aggregate]")
{
    aggregate_setup_count3();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    /* Non-JSON: cJSON_Parse returns NULL, function returns ESP_OK early */
    const char *payload = "not json";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));
    /* Payload should be unchanged */
    TEST_ASSERT_EQUAL(len, msg->payload_len);

    msg_pool_free(msg);
    aggregate_teardown();
}

TEST_CASE("aggregate defaults to window_count=10", "[aggregate]")
{
    aggregate_setup_default_window();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    /* Send 9 messages -- all should accumulate */
    for (int i = 0; i < 9; i++) {
        const char *payload = "{\"val\":1}";
        size_t len = strlen(payload);
        memcpy(msg->payload, payload, len);
        msg->payload_len = (uint16_t)len;
        TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, s_desc->process(s_ctx, msg));
    }

    /* 10th message should trigger emit */
    const char *payload = "{\"val\":1}";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));

    msg->payload[msg->payload_len] = '\0';
    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);

    cJSON *count = cJSON_GetObjectItem(out, "count");
    TEST_ASSERT_NOT_NULL(count);
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 10.0, count->valuedouble);

    cJSON *avg = cJSON_GetObjectItem(out, "avg");
    TEST_ASSERT_NOT_NULL(avg);
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 1.0, avg->valuedouble);

    cJSON_Delete(out);
    msg_pool_free(msg);
    aggregate_teardown();
}

TEST_CASE("aggregate tracks min and max with negative values", "[aggregate]")
{
    aggregate_setup_count3();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    set_temp_payload(msg, -5.0);
    s_desc->process(s_ctx, msg);
    set_temp_payload(msg, 0.0);
    s_desc->process(s_ctx, msg);
    set_temp_payload(msg, 5.0);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));

    msg->payload[msg->payload_len] = '\0';
    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);

    cJSON *min_val = cJSON_GetObjectItem(out, "min");
    TEST_ASSERT_NOT_NULL(min_val);
    TEST_ASSERT_DOUBLE_WITHIN(0.01, -5.0, min_val->valuedouble);

    cJSON *max_val = cJSON_GetObjectItem(out, "max");
    TEST_ASSERT_NOT_NULL(max_val);
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 5.0, max_val->valuedouble);

    cJSON *avg = cJSON_GetObjectItem(out, "avg");
    TEST_ASSERT_NOT_NULL(avg);
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 0.0, avg->valuedouble);

    cJSON_Delete(out);
    msg_pool_free(msg);
    aggregate_teardown();
}
