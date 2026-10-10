/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* range_check filter tests. Setup: msg_pool_init(), gateway_filters_register_modules(), init stage. Teardown: stop stage. */
#include "unity.h"
#include "message.h"
#include "module_registry.h"
#include "gateway_filters.h"
#include "cJSON.h"
#include <string.h>

static void *s_ctx;
static const module_descriptor_t *s_desc;

static void range_check_setup(void)
{
    msg_pool_init();
    gateway_filters_register_modules();
    s_desc = module_registry_find("range_check", MODULE_FILTER);
    TEST_ASSERT_NOT_NULL(s_desc);
    cJSON *config = cJSON_Parse("{\"field\":\"value\",\"min\":0,\"max\":100}");
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);
}

static void range_check_teardown(void)
{
    if (s_desc && s_desc->stop && s_ctx) {
        s_desc->stop(s_ctx);
        s_ctx = NULL;
    }
}

TEST_CASE("range_check in range passes", "[range_check]")
{
    range_check_setup();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);
    const char *payload = "{\"value\":50}";
    size_t len = strlen(payload);
    if (len > MSG_PAYLOAD_MAX) len = MSG_PAYLOAD_MAX;
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;

    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    range_check_teardown();
}

TEST_CASE("range_check out of range fails", "[range_check]")
{
    range_check_setup();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);
    const char *payload = "{\"value\":150}";
    size_t len = strlen(payload);
    if (len > MSG_PAYLOAD_MAX) len = MSG_PAYLOAD_MAX;
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;

    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);
    range_check_teardown();
}

TEST_CASE("range_check invalid JSON fails", "[range_check]")
{
    range_check_setup();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);
    const char *payload = "not json";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;

    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, err);
    range_check_teardown();
}
