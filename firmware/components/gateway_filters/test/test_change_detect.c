/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* change_detect filter tests. */
#include "unity.h"
#include "message.h"
#include "module_registry.h"
#include "gateway_filters.h"
#include "cJSON.h"
#include <string.h>

static void *s_ctx;
static const module_descriptor_t *s_desc;

/* ---- helpers ----------------------------------------------------------- */

static void set_payload(message_envelope_t *msg, const char *payload)
{
    size_t len = strlen(payload);
    if (len > MSG_PAYLOAD_MAX) len = MSG_PAYLOAD_MAX;
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;
}

static message_envelope_t *make_msg_value(double value)
{
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);
    char payload[64];
    snprintf(payload, sizeof(payload), "{\"temp\":%.4f}", value);
    set_payload(msg, payload);
    return msg;
}

/* ---- setup / teardown -------------------------------------------------- */

static void change_detect_setup(const char *field, double delta)
{
    msg_pool_init();
    gateway_filters_register_modules();
    s_desc = module_registry_find("change_detect", MODULE_FILTER);
    TEST_ASSERT_NOT_NULL(s_desc);

    char cfg_buf[128];
    snprintf(cfg_buf, sizeof(cfg_buf),
             "{\"field\":\"%s\",\"delta\":%.4f}", field, delta);
    cJSON *config = cJSON_Parse(cfg_buf);
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);
}

static void change_detect_teardown(void)
{
    if (s_desc && s_desc->stop && s_ctx) {
        s_desc->stop(s_ctx);
        s_ctx = NULL;
    }
}

/* ---- tests ------------------------------------------------------------- */

TEST_CASE("change_detect first value always passes", "[change_detect]")
{
    change_detect_setup("temp", 1.0);

    message_envelope_t *msg = make_msg_value(22.5);
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    change_detect_teardown();
}

TEST_CASE("change_detect value within deadband is suppressed", "[change_detect]")
{
    change_detect_setup("temp", 5.0);

    /* First value: 20.0 -- always passes */
    message_envelope_t *msg1 = make_msg_value(20.0);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg1));
    msg_pool_free(msg1);

    /* Second value: 22.0, change=2.0, delta=5.0 => suppressed */
    message_envelope_t *msg2 = make_msg_value(22.0);
    esp_err_t err = s_desc->process(s_ctx, msg2);
    msg_pool_free(msg2);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);

    change_detect_teardown();
}

TEST_CASE("change_detect value at exact delta passes", "[change_detect]")
{
    change_detect_setup("temp", 5.0);

    /* First value: 20.0 */
    message_envelope_t *msg1 = make_msg_value(20.0);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg1));
    msg_pool_free(msg1);

    /* Second value: 25.0, change=5.0, delta=5.0 => passes (>= comparison) */
    message_envelope_t *msg2 = make_msg_value(25.0);
    esp_err_t err = s_desc->process(s_ctx, msg2);
    msg_pool_free(msg2);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    change_detect_teardown();
}

TEST_CASE("change_detect value above delta passes", "[change_detect]")
{
    change_detect_setup("temp", 5.0);

    /* First value: 20.0 */
    message_envelope_t *msg1 = make_msg_value(20.0);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg1));
    msg_pool_free(msg1);

    /* Second value: 30.0, change=10.0, delta=5.0 => passes */
    message_envelope_t *msg2 = make_msg_value(30.0);
    esp_err_t err = s_desc->process(s_ctx, msg2);
    msg_pool_free(msg2);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    change_detect_teardown();
}

TEST_CASE("change_detect negative change exceeding delta passes", "[change_detect]")
{
    change_detect_setup("temp", 5.0);

    /* First value: 30.0 */
    message_envelope_t *msg1 = make_msg_value(30.0);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg1));
    msg_pool_free(msg1);

    /* Second value: 24.0, change=-6.0, |change|=6.0 >= 5.0 => passes */
    message_envelope_t *msg2 = make_msg_value(24.0);
    esp_err_t err = s_desc->process(s_ctx, msg2);
    msg_pool_free(msg2);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    change_detect_teardown();
}

TEST_CASE("change_detect last_value updates only on pass", "[change_detect]")
{
    change_detect_setup("temp", 5.0);

    /* First: 10.0 -- passes, last_value = 10.0 */
    message_envelope_t *msg1 = make_msg_value(10.0);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg1));
    msg_pool_free(msg1);

    /* Second: 13.0, |3| < 5 -- suppressed, last_value stays 10.0 */
    message_envelope_t *msg2 = make_msg_value(13.0);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, s_desc->process(s_ctx, msg2));
    msg_pool_free(msg2);

    /* Third: 14.0, |4| < 5 vs last_value=10.0 -- still suppressed */
    message_envelope_t *msg3 = make_msg_value(14.0);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, s_desc->process(s_ctx, msg3));
    msg_pool_free(msg3);

    /* Fourth: 15.0, |5| >= 5 vs last_value=10.0 -- passes, last_value = 15.0 */
    message_envelope_t *msg4 = make_msg_value(15.0);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg4));
    msg_pool_free(msg4);

    /* Fifth: 16.0, |1| < 5 vs last_value=15.0 -- suppressed */
    message_envelope_t *msg5 = make_msg_value(16.0);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, s_desc->process(s_ctx, msg5));
    msg_pool_free(msg5);

    change_detect_teardown();
}

TEST_CASE("change_detect invalid JSON passes through", "[change_detect]")
{
    change_detect_setup("temp", 1.0);

    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);
    set_payload(msg, "not json at all");

    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    change_detect_teardown();
}

TEST_CASE("change_detect missing field passes through", "[change_detect]")
{
    change_detect_setup("temp", 1.0);

    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);
    set_payload(msg, "{\"humidity\":55}");

    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    change_detect_teardown();
}

TEST_CASE("change_detect non-numeric field passes through", "[change_detect]")
{
    change_detect_setup("temp", 1.0);

    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);
    set_payload(msg, "{\"temp\":\"hot\"}");

    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    change_detect_teardown();
}

TEST_CASE("change_detect default delta is 1.0", "[change_detect]")
{
    msg_pool_init();
    gateway_filters_register_modules();
    s_desc = module_registry_find("change_detect", MODULE_FILTER);
    TEST_ASSERT_NOT_NULL(s_desc);

    /* Config with field only, no delta -- should default to 1.0 */
    cJSON *config = cJSON_Parse("{\"field\":\"temp\"}");
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);

    /* First: 10.0 -- passes */
    message_envelope_t *msg1 = make_msg_value(10.0);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg1));
    msg_pool_free(msg1);

    /* Second: 10.5, |0.5| < 1.0 -- suppressed */
    message_envelope_t *msg2 = make_msg_value(10.5);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, s_desc->process(s_ctx, msg2));
    msg_pool_free(msg2);

    /* Third: 11.0, |1.0| >= 1.0 -- passes */
    message_envelope_t *msg3 = make_msg_value(11.0);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg3));
    msg_pool_free(msg3);

    change_detect_teardown();
}

TEST_CASE("change_detect zero delta passes every change", "[change_detect]")
{
    change_detect_setup("temp", 0.0);

    /* First: 10.0 -- passes */
    message_envelope_t *msg1 = make_msg_value(10.0);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg1));
    msg_pool_free(msg1);

    /* Second: 10.0 (same value), |0.0| >= 0.0 -- passes */
    message_envelope_t *msg2 = make_msg_value(10.0);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg2));
    msg_pool_free(msg2);

    change_detect_teardown();
}
