/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* sign_payload transform tests.
 *
 * In the test environment, security_mgr_is_available() returns false
 * (no ATECC608C hardware), so sign_payload_process() should gracefully
 * skip signing and return ESP_OK with the payload unchanged.
 */
#include "unity.h"
#include "message.h"
#include "module_registry.h"
#include "gateway_transforms.h"
#include "cJSON.h"
#include <string.h>

extern const module_descriptor_t sign_payload_descriptor;

static void *s_ctx;
static const module_descriptor_t *s_desc;

static void sign_payload_setup(void)
{
    msg_pool_init();
    s_desc = &sign_payload_descriptor;
    TEST_ASSERT_NOT_NULL(s_desc);
    /* sign_payload_init ignores config */
    cJSON *config = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);
}

static void sign_payload_teardown(void)
{
    /* sign_payload has no stop function (not set in descriptor) */
    s_ctx = NULL;
}

TEST_CASE("sign_payload skips when ATECC608C unavailable", "[sign_payload]")
{
    sign_payload_setup();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    const char *payload = "{\"data\":\"test\"}";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;
    msg->flags = 0;

    /* security_mgr_is_available() returns false in test env ->
     * process returns ESP_OK and payload is unchanged */
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));

    /* Payload should be untouched */
    TEST_ASSERT_EQUAL(len, msg->payload_len);
    TEST_ASSERT_EQUAL_MEMORY(payload, msg->payload, len);

    /* MSG_FLAG_SIGNED should NOT be set */
    TEST_ASSERT_EQUAL(0, msg->flags & MSG_FLAG_SIGNED);

    msg_pool_free(msg);
    sign_payload_teardown();
}

TEST_CASE("sign_payload preserves existing flags when skipping", "[sign_payload]")
{
    sign_payload_setup();
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);

    const char *payload = "{\"sensor\":42}";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;
    msg->flags = MSG_FLAG_NEEDS_SIGN;  /* pre-existing flag */

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));

    /* Original flags should be preserved, SIGNED not added */
    TEST_ASSERT_EQUAL(MSG_FLAG_NEEDS_SIGN, msg->flags & MSG_FLAG_NEEDS_SIGN);
    TEST_ASSERT_EQUAL(0, msg->flags & MSG_FLAG_SIGNED);

    /* Payload unchanged */
    TEST_ASSERT_EQUAL(len, msg->payload_len);

    msg_pool_free(msg);
    sign_payload_teardown();
}

TEST_CASE("sign_payload init succeeds with NULL config fields", "[sign_payload]")
{
    msg_pool_init();
    s_desc = &sign_payload_descriptor;
    TEST_ASSERT_NOT_NULL(s_desc);

    /* sign_payload_init casts config to void, so any config works */
    void *ctx = NULL;
    cJSON *config = cJSON_Parse("{\"irrelevant\":true}");
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &ctx));
    cJSON_Delete(config);

    /* ctx is set to NULL by the init function (no state needed) */
    TEST_ASSERT_NULL(ctx);

    sign_payload_teardown();
}

TEST_CASE("sign_payload descriptor has correct metadata", "[sign_payload]")
{
    s_desc = &sign_payload_descriptor;
    TEST_ASSERT_EQUAL_STRING("sign_payload", s_desc->name);
    TEST_ASSERT_EQUAL(MODULE_TRANSFORM, s_desc->type);
    TEST_ASSERT_NOT_NULL(s_desc->init);
    TEST_ASSERT_NOT_NULL(s_desc->process);
    /* sign_payload has no stop function */
    TEST_ASSERT_NULL(s_desc->stop);
}
