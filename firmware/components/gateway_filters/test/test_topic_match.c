/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* topic_match filter tests. */
#include "unity.h"
#include "message.h"
#include "module_registry.h"
#include "gateway_filters.h"
#include "cJSON.h"
#include <string.h>

static void *s_ctx;
static const module_descriptor_t *s_desc;

/* ---- helpers ----------------------------------------------------------- */

static message_envelope_t *make_msg_topic(const char *topic)
{
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);
    strncpy(msg->topic, topic, sizeof(msg->topic) - 1);
    const char *payload = "{}";
    memcpy(msg->payload, payload, strlen(payload));
    msg->payload_len = (uint16_t)strlen(payload);
    return msg;
}

/* ---- setup / teardown -------------------------------------------------- */

static void topic_match_setup(const char *pattern, bool invert)
{
    msg_pool_init();
    gateway_filters_register_modules();
    s_desc = module_registry_find("topic_match", MODULE_FILTER);
    TEST_ASSERT_NOT_NULL(s_desc);

    char cfg_buf[128];
    snprintf(cfg_buf, sizeof(cfg_buf),
             "{\"pattern\":\"%s\",\"invert\":%s}",
             pattern, invert ? "true" : "false");
    cJSON *config = cJSON_Parse(cfg_buf);
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);
}

static void topic_match_teardown(void)
{
    if (s_desc && s_desc->stop && s_ctx) {
        s_desc->stop(s_ctx);
        s_ctx = NULL;
    }
}

/* ---- tests: exact match ------------------------------------------------ */

TEST_CASE("topic_match exact pattern matches", "[topic_match]")
{
    topic_match_setup("sensors/temp", false);

    message_envelope_t *msg = make_msg_topic("sensors/temp");
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    topic_match_teardown();
}

TEST_CASE("topic_match exact pattern rejects non-match", "[topic_match]")
{
    topic_match_setup("sensors/temp", false);

    message_envelope_t *msg = make_msg_topic("sensors/humidity");
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);

    topic_match_teardown();
}

/* ---- tests: single-level wildcard (+) ---------------------------------- */

TEST_CASE("topic_match plus wildcard matches one level", "[topic_match]")
{
    topic_match_setup("sensors/+/data", false);

    message_envelope_t *msg = make_msg_topic("sensors/temp/data");
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    topic_match_teardown();
}

TEST_CASE("topic_match plus wildcard does not match multiple levels", "[topic_match]")
{
    topic_match_setup("sensors/+/data", false);

    message_envelope_t *msg = make_msg_topic("sensors/a/b/data");
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);

    topic_match_teardown();
}

TEST_CASE("topic_match plus wildcard at end matches one level", "[topic_match]")
{
    topic_match_setup("sensors/+", false);

    message_envelope_t *msg1 = make_msg_topic("sensors/temp");
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg1));
    msg_pool_free(msg1);

    message_envelope_t *msg2 = make_msg_topic("sensors/humidity");
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg2));
    msg_pool_free(msg2);

    topic_match_teardown();
}

/* ---- tests: multi-level wildcard (#) ----------------------------------- */

TEST_CASE("topic_match hash wildcard matches everything below", "[topic_match]")
{
    topic_match_setup("sensors/#", false);

    message_envelope_t *msg1 = make_msg_topic("sensors/temp");
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg1));
    msg_pool_free(msg1);

    message_envelope_t *msg2 = make_msg_topic("sensors/temp/data");
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg2));
    msg_pool_free(msg2);

    message_envelope_t *msg3 = make_msg_topic("sensors/a/b/c/d");
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg3));
    msg_pool_free(msg3);

    topic_match_teardown();
}

TEST_CASE("topic_match hash alone matches everything", "[topic_match]")
{
    topic_match_setup("#", false);

    message_envelope_t *msg = make_msg_topic("any/topic/at/all");
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    topic_match_teardown();
}

TEST_CASE("topic_match hash does not match different prefix", "[topic_match]")
{
    topic_match_setup("sensors/#", false);

    message_envelope_t *msg = make_msg_topic("actuators/valve");
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);

    topic_match_teardown();
}

/* ---- tests: invert mode ------------------------------------------------ */

TEST_CASE("topic_match invert rejects matching topic", "[topic_match]")
{
    topic_match_setup("sensors/temp", true);

    message_envelope_t *msg = make_msg_topic("sensors/temp");
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);

    topic_match_teardown();
}

TEST_CASE("topic_match invert passes non-matching topic", "[topic_match]")
{
    topic_match_setup("sensors/temp", true);

    message_envelope_t *msg = make_msg_topic("sensors/humidity");
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    topic_match_teardown();
}

TEST_CASE("topic_match invert with hash wildcard", "[topic_match]")
{
    topic_match_setup("debug/#", true);

    /* Matching topic should be rejected when inverted */
    message_envelope_t *msg1 = make_msg_topic("debug/verbose/trace");
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, s_desc->process(s_ctx, msg1));
    msg_pool_free(msg1);

    /* Non-matching topic should pass when inverted */
    message_envelope_t *msg2 = make_msg_topic("sensors/temp");
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg2));
    msg_pool_free(msg2);

    topic_match_teardown();
}

/* ---- tests: edge cases ------------------------------------------------- */

TEST_CASE("topic_match empty topic rejected by non-empty pattern", "[topic_match]")
{
    topic_match_setup("sensors/temp", false);

    message_envelope_t *msg = make_msg_topic("");
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);

    topic_match_teardown();
}

TEST_CASE("topic_match partial topic mismatch rejected", "[topic_match]")
{
    topic_match_setup("sensors/temp", false);

    /* Topic is a prefix of pattern */
    message_envelope_t *msg1 = make_msg_topic("sensors");
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, s_desc->process(s_ctx, msg1));
    msg_pool_free(msg1);

    /* Topic extends beyond pattern */
    message_envelope_t *msg2 = make_msg_topic("sensors/temp/extra");
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, s_desc->process(s_ctx, msg2));
    msg_pool_free(msg2);

    topic_match_teardown();
}
