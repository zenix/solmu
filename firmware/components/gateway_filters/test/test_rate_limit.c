/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* rate_limit filter tests.
 *
 * Note: rate_limit_process() uses xTaskGetTickCount() for token refill, so
 * we cannot precisely control wall-clock time.  Tests are designed to be
 * deterministic by:
 *   - Using a very large refill_ms so no tokens are refilled during the test.
 *   - Testing token exhaustion by consuming all tokens and verifying reject.
 */
#include "unity.h"
#include "message.h"
#include "module_registry.h"
#include "gateway_filters.h"
#include "cJSON.h"
#include <string.h>

static void *s_ctx;
static const module_descriptor_t *s_desc;

/* ---- helpers ----------------------------------------------------------- */

static message_envelope_t *make_msg(void)
{
    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);
    strncpy(msg->device_id, "sensor-01", sizeof(msg->device_id) - 1);
    strncpy(msg->topic, "sensors/temp", sizeof(msg->topic) - 1);
    const char *payload = "{\"temp\":22.5}";
    size_t len = strlen(payload);
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;
    return msg;
}

/* ---- setup / teardown -------------------------------------------------- */

static void rate_limit_setup(uint32_t max_tokens, uint32_t refill_ms)
{
    msg_pool_init();
    gateway_filters_register_modules();
    s_desc = module_registry_find("rate_limit", MODULE_FILTER);
    TEST_ASSERT_NOT_NULL(s_desc);

    char cfg_buf[128];
    snprintf(cfg_buf, sizeof(cfg_buf),
             "{\"max_tokens\":%lu,\"refill_ms\":%lu,\"key\":\"device\"}",
             (unsigned long)max_tokens, (unsigned long)refill_ms);
    cJSON *config = cJSON_Parse(cfg_buf);
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);
}

static void rate_limit_teardown(void)
{
    if (s_desc && s_desc->stop && s_ctx) {
        s_desc->stop(s_ctx);
        s_ctx = NULL;
    }
}

/* ---- tests ------------------------------------------------------------- */

TEST_CASE("rate_limit first message passes", "[rate_limit]")
{
    rate_limit_setup(10, 999999);  /* 10 tokens, effectively no refill */

    message_envelope_t *msg = make_msg();
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    rate_limit_teardown();
}

TEST_CASE("rate_limit allows up to max_tokens messages", "[rate_limit]")
{
    const uint32_t max = 5;
    rate_limit_setup(max, 999999);

    /* All 5 tokens should be consumed successfully */
    for (uint32_t i = 0; i < max; i++) {
        message_envelope_t *msg = make_msg();
        esp_err_t err = s_desc->process(s_ctx, msg);
        msg_pool_free(msg);
        TEST_ASSERT_EQUAL_MESSAGE(ESP_OK, err, "Expected pass while tokens remain");
    }

    /* Next message should be rejected -- no tokens left */
    message_envelope_t *msg = make_msg();
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);

    rate_limit_teardown();
}

TEST_CASE("rate_limit rejects after all tokens consumed", "[rate_limit]")
{
    rate_limit_setup(1, 999999);  /* Only 1 token */

    /* Consume the single token */
    message_envelope_t *msg1 = make_msg();
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg1));
    msg_pool_free(msg1);

    /* Second message should be rejected */
    message_envelope_t *msg2 = make_msg();
    esp_err_t err = s_desc->process(s_ctx, msg2);
    msg_pool_free(msg2);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);

    /* Third also rejected */
    message_envelope_t *msg3 = make_msg();
    err = s_desc->process(s_ctx, msg3);
    msg_pool_free(msg3);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);

    rate_limit_teardown();
}

TEST_CASE("rate_limit with zero max_tokens rejects immediately", "[rate_limit]")
{
    msg_pool_init();
    gateway_filters_register_modules();
    s_desc = module_registry_find("rate_limit", MODULE_FILTER);
    TEST_ASSERT_NOT_NULL(s_desc);

    /* max_tokens = 0 means no messages are allowed.
     * Note: init sets tokens = max_tokens = 0 */
    cJSON *config = cJSON_Parse("{\"max_tokens\":0,\"refill_ms\":999999}");
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);

    message_envelope_t *msg = make_msg();
    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);

    rate_limit_teardown();
}

TEST_CASE("rate_limit default config values", "[rate_limit]")
{
    msg_pool_init();
    gateway_filters_register_modules();
    s_desc = module_registry_find("rate_limit", MODULE_FILTER);
    TEST_ASSERT_NOT_NULL(s_desc);

    /* Empty config -- defaults: max_tokens=10, refill_ms=1000 */
    cJSON *config = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);

    /* With default max_tokens=10, first 10 messages should pass */
    for (int i = 0; i < 10; i++) {
        message_envelope_t *msg = make_msg();
        esp_err_t err = s_desc->process(s_ctx, msg);
        msg_pool_free(msg);
        TEST_ASSERT_EQUAL_MESSAGE(ESP_OK, err, "Expected pass with default 10 tokens");
    }

    rate_limit_teardown();
}

TEST_CASE("rate_limit tokens refill over time", "[rate_limit]")
{
    /* Use a very short refill so tokens refill quickly in real time.
     * refill_ms=1 means 1 token per millisecond. */
    rate_limit_setup(2, 1);

    /* Consume both tokens */
    message_envelope_t *msg1 = make_msg();
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg1));
    msg_pool_free(msg1);

    message_envelope_t *msg2 = make_msg();
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg2));
    msg_pool_free(msg2);

    /* Wait enough time for at least 1 token to refill.
     * With refill_ms=1 and portTICK_PERIOD_MS typically 1,
     * waiting 10ms should give plenty of tokens. */
    vTaskDelay(pdMS_TO_TICKS(20));

    message_envelope_t *msg3 = make_msg();
    esp_err_t err = s_desc->process(s_ctx, msg3);
    msg_pool_free(msg3);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    rate_limit_teardown();
}
