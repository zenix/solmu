/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* nanopb_decode transform tests. */
#include "unity.h"
#include "message.h"
#include "module_registry.h"
#include "gateway_transforms.h"
#include "cJSON.h"
#include <string.h>

extern const module_descriptor_t nanopb_decode_descriptor;

static void *s_ctx;
static const module_descriptor_t *s_desc;

static void nanopb_decode_setup(void)
{
    msg_pool_init();
    s_desc = &nanopb_decode_descriptor;
    TEST_ASSERT_NOT_NULL(s_desc);
    /* nanopb_decode_init ignores config, uses *ctx = NULL */
    cJSON *config = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);
}

static void nanopb_decode_teardown(void)
{
    /* nanopb_decode has no stop function (not set in descriptor) */
    s_ctx = NULL;
}

/*
 * TLV format: [tag:1] [type:1] [length:2LE] [value:N]
 *   0x01 = float64 (8 bytes), 0x02 = string, 0x03 = int32 (4 bytes)
 *
 * Decoded keys are "field_<tag>".
 */

/* Helper: build a TLV int32 record in a buffer, return bytes written */
static size_t build_tlv_int32(uint8_t *buf, uint8_t tag, int32_t val)
{
    buf[0] = tag;
    buf[1] = 0x03;
    buf[2] = 4;
    buf[3] = 0;
    memcpy(&buf[4], &val, sizeof(int32_t));
    return 8;
}

/* Helper: build a TLV float64 record */
static size_t build_tlv_double(uint8_t *buf, uint8_t tag, double val)
{
    buf[0] = tag;
    buf[1] = 0x01;
    buf[2] = 8;
    buf[3] = 0;
    memcpy(&buf[4], &val, sizeof(double));
    return 12;
}

/* Helper: build a TLV string record */
static size_t build_tlv_string(uint8_t *buf, uint8_t tag, const char *str)
{
    size_t slen = strlen(str);
    buf[0] = tag;
    buf[1] = 0x02;
    buf[2] = (uint8_t)(slen & 0xFF);
    buf[3] = (uint8_t)((slen >> 8) & 0xFF);
    memcpy(&buf[4], str, slen);
    return 4 + slen;
}

TEST_CASE("nanopb_decode decodes int32 field", "[nanopb_decode]")
{
    nanopb_decode_setup();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    size_t pos = 0;
    pos += build_tlv_int32(msg->payload, 1, 42);
    msg->payload_len = (uint16_t)pos;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));
    msg->payload[msg->payload_len] = '\0';

    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);

    cJSON *f1 = cJSON_GetObjectItem(out, "field_1");
    TEST_ASSERT_NOT_NULL(f1);
    TEST_ASSERT_TRUE(cJSON_IsNumber(f1));
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 42.0, f1->valuedouble);

    cJSON_Delete(out);
    msg_pool_free(msg);
    nanopb_decode_teardown();
}

TEST_CASE("nanopb_decode decodes float64 field", "[nanopb_decode]")
{
    nanopb_decode_setup();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    size_t pos = 0;
    pos += build_tlv_double(msg->payload, 1, 22.5);
    msg->payload_len = (uint16_t)pos;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));
    msg->payload[msg->payload_len] = '\0';

    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);

    cJSON *f1 = cJSON_GetObjectItem(out, "field_1");
    TEST_ASSERT_NOT_NULL(f1);
    TEST_ASSERT_TRUE(cJSON_IsNumber(f1));
    TEST_ASSERT_DOUBLE_WITHIN(0.001, 22.5, f1->valuedouble);

    cJSON_Delete(out);
    msg_pool_free(msg);
    nanopb_decode_teardown();
}

TEST_CASE("nanopb_decode decodes string field", "[nanopb_decode]")
{
    nanopb_decode_setup();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    size_t pos = 0;
    pos += build_tlv_string(msg->payload, 1, "hello");
    msg->payload_len = (uint16_t)pos;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));
    msg->payload[msg->payload_len] = '\0';

    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);

    cJSON *f1 = cJSON_GetObjectItem(out, "field_1");
    TEST_ASSERT_NOT_NULL(f1);
    TEST_ASSERT_TRUE(cJSON_IsString(f1));
    TEST_ASSERT_EQUAL_STRING("hello", f1->valuestring);

    cJSON_Delete(out);
    msg_pool_free(msg);
    nanopb_decode_teardown();
}

TEST_CASE("nanopb_decode decodes multiple fields", "[nanopb_decode]")
{
    nanopb_decode_setup();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    size_t pos = 0;
    pos += build_tlv_int32(&msg->payload[pos], 1, 100);
    pos += build_tlv_double(&msg->payload[pos], 2, 3.14);
    pos += build_tlv_string(&msg->payload[pos], 3, "abc");
    msg->payload_len = (uint16_t)pos;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));
    msg->payload[msg->payload_len] = '\0';

    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);

    cJSON *f1 = cJSON_GetObjectItem(out, "field_1");
    TEST_ASSERT_NOT_NULL(f1);
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 100.0, f1->valuedouble);

    cJSON *f2 = cJSON_GetObjectItem(out, "field_2");
    TEST_ASSERT_NOT_NULL(f2);
    TEST_ASSERT_DOUBLE_WITHIN(0.001, 3.14, f2->valuedouble);

    cJSON *f3 = cJSON_GetObjectItem(out, "field_3");
    TEST_ASSERT_NOT_NULL(f3);
    TEST_ASSERT_EQUAL_STRING("abc", f3->valuestring);

    cJSON_Delete(out);
    msg_pool_free(msg);
    nanopb_decode_teardown();
}

TEST_CASE("nanopb_decode handles empty payload", "[nanopb_decode]")
{
    nanopb_decode_setup();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    msg->payload_len = 0;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));
    msg->payload[msg->payload_len] = '\0';

    /* Should produce empty JSON object "{}" */
    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);
    TEST_ASSERT_NULL(out->child);  /* no fields */

    cJSON_Delete(out);
    msg_pool_free(msg);
    nanopb_decode_teardown();
}

TEST_CASE("nanopb_decode encode-decode roundtrip", "[nanopb_decode]")
{
    /* Encode with nanopb_encode, then decode with nanopb_decode.
     * Verify the roundtrip preserves values (field names change to field_N). */
    extern const module_descriptor_t nanopb_encode_descriptor;

    msg_pool_init();
    const module_descriptor_t *enc_desc = &nanopb_encode_descriptor;
    const module_descriptor_t *dec_desc = &nanopb_decode_descriptor;

    void *enc_ctx = NULL;
    void *dec_ctx = NULL;

    cJSON *enc_config = cJSON_Parse("{\"proto\":\"test\"}");
    TEST_ASSERT_EQUAL(ESP_OK, enc_desc->init(enc_config, &enc_ctx));
    cJSON_Delete(enc_config);

    cJSON *dec_config = cJSON_Parse("{}");
    TEST_ASSERT_EQUAL(ESP_OK, dec_desc->init(dec_config, &dec_ctx));
    cJSON_Delete(dec_config);

    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    const char *payload = "{\"temp\":25,\"name\":\"sensor\"}";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;

    /* Encode */
    TEST_ASSERT_EQUAL(ESP_OK, enc_desc->process(enc_ctx, msg));
    TEST_ASSERT_TRUE(msg->payload_len > 0);

    /* Decode */
    TEST_ASSERT_EQUAL(ESP_OK, dec_desc->process(dec_ctx, msg));
    msg->payload[msg->payload_len] = '\0';

    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);

    /* "temp" was field 1 (int 25), "name" was field 2 (string "sensor") */
    cJSON *f1 = cJSON_GetObjectItem(out, "field_1");
    TEST_ASSERT_NOT_NULL(f1);
    TEST_ASSERT_TRUE(cJSON_IsNumber(f1));
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 25.0, f1->valuedouble);

    cJSON *f2 = cJSON_GetObjectItem(out, "field_2");
    TEST_ASSERT_NOT_NULL(f2);
    TEST_ASSERT_TRUE(cJSON_IsString(f2));
    TEST_ASSERT_EQUAL_STRING("sensor", f2->valuestring);

    cJSON_Delete(out);
    msg_pool_free(msg);

    if (enc_desc->stop) enc_desc->stop(enc_ctx);
    /* dec_desc has no stop */
}

TEST_CASE("nanopb_decode truncated TLV stops gracefully", "[nanopb_decode]")
{
    nanopb_decode_setup();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    /* Build a valid field, then a truncated one (header says 4 bytes but only 2 available) */
    size_t pos = 0;
    pos += build_tlv_int32(msg->payload, 1, 77);
    /* Fake truncated header: tag=2, type=0x03, len=4 but no value bytes */
    msg->payload[pos] = 2;
    msg->payload[pos + 1] = 0x03;
    msg->payload[pos + 2] = 4;
    msg->payload[pos + 3] = 0;
    pos += 4;  /* header only, no value */
    msg->payload_len = (uint16_t)pos;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));
    msg->payload[msg->payload_len] = '\0';

    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);

    /* First field should have been decoded */
    cJSON *f1 = cJSON_GetObjectItem(out, "field_1");
    TEST_ASSERT_NOT_NULL(f1);
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 77.0, f1->valuedouble);

    /* Truncated second field should not appear */
    TEST_ASSERT_NULL(cJSON_GetObjectItem(out, "field_2"));

    cJSON_Delete(out);
    msg_pool_free(msg);
    nanopb_decode_teardown();
}
