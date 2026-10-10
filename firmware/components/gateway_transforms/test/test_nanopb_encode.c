/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* nanopb_encode transform tests. */
#include "unity.h"
#include "message.h"
#include "module_registry.h"
#include "gateway_transforms.h"
#include "cJSON.h"
#include <string.h>

extern const module_descriptor_t nanopb_encode_descriptor;

static void *s_ctx;
static const module_descriptor_t *s_desc;

static void nanopb_encode_setup(void)
{
    msg_pool_init();
    s_desc = &nanopb_encode_descriptor;
    TEST_ASSERT_NOT_NULL(s_desc);
    cJSON *config = cJSON_Parse("{\"proto\":\"sensor_reading\"}");
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);
}

static void nanopb_encode_teardown(void)
{
    if (s_desc && s_desc->stop && s_ctx) {
        s_desc->stop(s_ctx);
        s_ctx = NULL;
    }
}

/*
 * TLV format: [tag:1] [type:1] [length:2LE] [value:N]
 *   0x01 = float64 (8 bytes), 0x02 = string, 0x03 = int32 (4 bytes)
 *
 * Field tags start at 1 and increment for each JSON field.
 * Integer detection: if valuedouble == (double)(int32_t)valuedouble then int32.
 */

TEST_CASE("nanopb_encode encodes integer field", "[nanopb_encode]")
{
    nanopb_encode_setup();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    const char *payload = "{\"count\":42}";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));

    /* Expected: tag=1, type=0x03 (int32), len=4LE, value=42 as int32 */
    TEST_ASSERT_EQUAL(8, msg->payload_len);  /* 4-byte header + 4-byte int32 */
    TEST_ASSERT_EQUAL_UINT8(1, msg->payload[0]);     /* tag */
    TEST_ASSERT_EQUAL_UINT8(0x03, msg->payload[1]);  /* type: int32 */
    TEST_ASSERT_EQUAL_UINT8(4, msg->payload[2]);     /* length low byte */
    TEST_ASSERT_EQUAL_UINT8(0, msg->payload[3]);     /* length high byte */

    int32_t decoded_val;
    memcpy(&decoded_val, &msg->payload[4], sizeof(int32_t));
    TEST_ASSERT_EQUAL_INT32(42, decoded_val);

    msg_pool_free(msg);
    nanopb_encode_teardown();
}

TEST_CASE("nanopb_encode encodes float field", "[nanopb_encode]")
{
    nanopb_encode_setup();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    const char *payload = "{\"temperature\":22.5}";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));

    /* Expected: tag=1, type=0x01 (float64), len=8LE, value=22.5 as double */
    TEST_ASSERT_EQUAL(12, msg->payload_len);  /* 4-byte header + 8-byte double */
    TEST_ASSERT_EQUAL_UINT8(1, msg->payload[0]);     /* tag */
    TEST_ASSERT_EQUAL_UINT8(0x01, msg->payload[1]);  /* type: float64 */
    TEST_ASSERT_EQUAL_UINT8(8, msg->payload[2]);     /* length low byte */
    TEST_ASSERT_EQUAL_UINT8(0, msg->payload[3]);     /* length high byte */

    double decoded_val;
    memcpy(&decoded_val, &msg->payload[4], sizeof(double));
    TEST_ASSERT_DOUBLE_WITHIN(0.001, 22.5, decoded_val);

    msg_pool_free(msg);
    nanopb_encode_teardown();
}

TEST_CASE("nanopb_encode encodes string field", "[nanopb_encode]")
{
    nanopb_encode_setup();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    const char *payload = "{\"name\":\"sensor-A\"}";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));

    /* "sensor-A" is 8 chars. Expected: 4-byte header + 8-byte string = 12 bytes */
    TEST_ASSERT_EQUAL(12, msg->payload_len);
    TEST_ASSERT_EQUAL_UINT8(1, msg->payload[0]);     /* tag */
    TEST_ASSERT_EQUAL_UINT8(0x02, msg->payload[1]);  /* type: string */
    TEST_ASSERT_EQUAL_UINT8(8, msg->payload[2]);     /* length low byte */
    TEST_ASSERT_EQUAL_UINT8(0, msg->payload[3]);     /* length high byte */

    char decoded_str[16] = {0};
    memcpy(decoded_str, &msg->payload[4], 8);
    TEST_ASSERT_EQUAL_STRING("sensor-A", decoded_str);

    msg_pool_free(msg);
    nanopb_encode_teardown();
}

TEST_CASE("nanopb_encode encodes multiple fields", "[nanopb_encode]")
{
    nanopb_encode_setup();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    /* Two integer fields */
    const char *payload = "{\"a\":10,\"b\":20}";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));

    /* Two int32 fields: 8 bytes each = 16 bytes total */
    TEST_ASSERT_EQUAL(16, msg->payload_len);

    /* First field: tag=1 */
    TEST_ASSERT_EQUAL_UINT8(1, msg->payload[0]);
    TEST_ASSERT_EQUAL_UINT8(0x03, msg->payload[1]);
    int32_t val_a;
    memcpy(&val_a, &msg->payload[4], sizeof(int32_t));
    TEST_ASSERT_EQUAL_INT32(10, val_a);

    /* Second field: tag=2 */
    TEST_ASSERT_EQUAL_UINT8(2, msg->payload[8]);
    TEST_ASSERT_EQUAL_UINT8(0x03, msg->payload[9]);
    int32_t val_b;
    memcpy(&val_b, &msg->payload[12], sizeof(int32_t));
    TEST_ASSERT_EQUAL_INT32(20, val_b);

    msg_pool_free(msg);
    nanopb_encode_teardown();
}

TEST_CASE("nanopb_encode passes through non-JSON payload", "[nanopb_encode]")
{
    nanopb_encode_setup();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    const char *payload = "this is not json";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;

    /* Non-JSON should pass through unchanged */
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));
    TEST_ASSERT_EQUAL(len, msg->payload_len);
    TEST_ASSERT_EQUAL_MEMORY(payload, msg->payload, len);

    msg_pool_free(msg);
    nanopb_encode_teardown();
}

TEST_CASE("nanopb_encode handles empty JSON object", "[nanopb_encode]")
{
    nanopb_encode_setup();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    const char *payload = "{}";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));
    /* No fields to encode -> payload_len should be 0 */
    TEST_ASSERT_EQUAL(0, msg->payload_len);

    msg_pool_free(msg);
    nanopb_encode_teardown();
}
