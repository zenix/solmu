/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* unit_convert transform tests. Setup: msg_pool_init(), init stage. Teardown: stop stage. */
#include "unity.h"
#include "message.h"
#include "module_registry.h"
#include "gateway_transforms.h"
#include "cJSON.h"
#include <string.h>

/* Use descriptor directly so test does not depend on registry order/capacity. */
extern const module_descriptor_t unit_convert_descriptor;

static void *s_ctx;
static const module_descriptor_t *s_desc;

static void unit_convert_setup(void)
{
    msg_pool_init();
    s_desc = &unit_convert_descriptor;
    TEST_ASSERT_NOT_NULL(s_desc);
    cJSON *config = cJSON_Parse("{\"field\":\"raw\",\"m\":0.01,\"b\":0}");
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);
}

static void unit_convert_teardown(void)
{
    if (s_desc && s_desc->stop && s_ctx) {
        s_desc->stop(s_ctx);
        s_ctx = NULL;
    }
}

TEST_CASE("unit_convert transforms field", "[unit_convert]")
{
    unit_convert_setup();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);
    const char *payload = "{\"raw\":1000}";
    size_t len = strlen(payload);
    if (len > MSG_PAYLOAD_MAX) len = MSG_PAYLOAD_MAX;
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));
    msg->payload[msg->payload_len] = '\0';
    cJSON *out = cJSON_Parse((char *)msg->payload);
    TEST_ASSERT_NOT_NULL(out);
    cJSON *raw = cJSON_GetObjectItem(out, "raw");
    TEST_ASSERT_NOT_NULL(raw);
    TEST_ASSERT_TRUE(cJSON_IsNumber(raw));
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 10.0, raw->valuedouble);  /* 0.01 * 1000 = 10 */
    cJSON_Delete(out);
    msg_pool_free(msg);
    unit_convert_teardown();
}
