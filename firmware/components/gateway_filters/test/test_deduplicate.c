/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* deduplicate filter tests. */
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

/* ---- setup / teardown -------------------------------------------------- */

static void dedup_setup(uint32_t window_ms)
{
    msg_pool_init();
    gateway_filters_register_modules();
    s_desc = module_registry_find("deduplicate", MODULE_FILTER);
    TEST_ASSERT_NOT_NULL(s_desc);

    char cfg_buf[64];
    snprintf(cfg_buf, sizeof(cfg_buf), "{\"window_ms\":%lu}", (unsigned long)window_ms);
    cJSON *config = cJSON_Parse(cfg_buf);
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);
}

static void dedup_setup_default(void)
{
    dedup_setup(5000);
}

static void dedup_teardown(void)
{
    if (s_desc && s_desc->stop && s_ctx) {
        s_desc->stop(s_ctx);
        s_ctx = NULL;
    }
}

/* ---- tests ------------------------------------------------------------- */

TEST_CASE("deduplicate first message passes", "[deduplicate]")
{
    dedup_setup_default();

    message_envelope_t *msg = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg);
    strncpy(msg->device_id, "sensor-01", sizeof(msg->device_id) - 1);
    set_payload(msg, "{\"temp\":22.5}");
    msg->timestamp_ms = 1000;

    esp_err_t err = s_desc->process(s_ctx, msg);
    msg_pool_free(msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    dedup_teardown();
}

TEST_CASE("deduplicate identical message within window is rejected", "[deduplicate]")
{
    dedup_setup_default();

    /* First message */
    message_envelope_t *msg1 = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg1);
    strncpy(msg1->device_id, "sensor-01", sizeof(msg1->device_id) - 1);
    set_payload(msg1, "{\"temp\":22.5}");
    msg1->timestamp_ms = 1000;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg1));
    msg_pool_free(msg1);

    /* Duplicate message within window */
    message_envelope_t *msg2 = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg2);
    strncpy(msg2->device_id, "sensor-01", sizeof(msg2->device_id) - 1);
    set_payload(msg2, "{\"temp\":22.5}");
    msg2->timestamp_ms = 2000;

    esp_err_t err = s_desc->process(s_ctx, msg2);
    msg_pool_free(msg2);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);

    dedup_teardown();
}

TEST_CASE("deduplicate identical message outside window passes", "[deduplicate]")
{
    dedup_setup(1000);  /* 1 second window */

    /* First message */
    message_envelope_t *msg1 = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg1);
    strncpy(msg1->device_id, "sensor-01", sizeof(msg1->device_id) - 1);
    set_payload(msg1, "{\"temp\":22.5}");
    msg1->timestamp_ms = 1000;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg1));
    msg_pool_free(msg1);

    /* Same message but after window expired */
    message_envelope_t *msg2 = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg2);
    strncpy(msg2->device_id, "sensor-01", sizeof(msg2->device_id) - 1);
    set_payload(msg2, "{\"temp\":22.5}");
    msg2->timestamp_ms = 3000;  /* 2s later, window is 1s */

    esp_err_t err = s_desc->process(s_ctx, msg2);
    msg_pool_free(msg2);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    dedup_teardown();
}

TEST_CASE("deduplicate different payload passes", "[deduplicate]")
{
    dedup_setup_default();

    message_envelope_t *msg1 = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg1);
    strncpy(msg1->device_id, "sensor-01", sizeof(msg1->device_id) - 1);
    set_payload(msg1, "{\"temp\":22.5}");
    msg1->timestamp_ms = 1000;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg1));
    msg_pool_free(msg1);

    /* Different payload from same device */
    message_envelope_t *msg2 = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg2);
    strncpy(msg2->device_id, "sensor-01", sizeof(msg2->device_id) - 1);
    set_payload(msg2, "{\"temp\":23.0}");
    msg2->timestamp_ms = 2000;

    esp_err_t err = s_desc->process(s_ctx, msg2);
    msg_pool_free(msg2);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    dedup_teardown();
}

TEST_CASE("deduplicate different device same payload passes", "[deduplicate]")
{
    dedup_setup_default();

    message_envelope_t *msg1 = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg1);
    strncpy(msg1->device_id, "sensor-01", sizeof(msg1->device_id) - 1);
    set_payload(msg1, "{\"temp\":22.5}");
    msg1->timestamp_ms = 1000;

    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg1));
    msg_pool_free(msg1);

    /* Same payload but different device_id */
    message_envelope_t *msg2 = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg2);
    strncpy(msg2->device_id, "sensor-02", sizeof(msg2->device_id) - 1);
    set_payload(msg2, "{\"temp\":22.5}");
    msg2->timestamp_ms = 2000;

    esp_err_t err = s_desc->process(s_ctx, msg2);
    msg_pool_free(msg2);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    dedup_teardown();
}

TEST_CASE("deduplicate default window_ms is 5000", "[deduplicate]")
{
    msg_pool_init();
    gateway_filters_register_modules();
    s_desc = module_registry_find("deduplicate", MODULE_FILTER);
    TEST_ASSERT_NOT_NULL(s_desc);

    /* Empty config -- should use default window of 5000ms */
    cJSON *config = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(config);
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->init(config, &s_ctx));
    cJSON_Delete(config);

    /* Send first message */
    message_envelope_t *msg1 = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg1);
    strncpy(msg1->device_id, "dev-a", sizeof(msg1->device_id) - 1);
    set_payload(msg1, "hello");
    msg1->timestamp_ms = 1000;
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg1));
    msg_pool_free(msg1);

    /* Same message at 5999ms (still within 5000ms window of first at 1000) */
    message_envelope_t *msg2 = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg2);
    strncpy(msg2->device_id, "dev-a", sizeof(msg2->device_id) - 1);
    set_payload(msg2, "hello");
    msg2->timestamp_ms = 5999;
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, s_desc->process(s_ctx, msg2));
    msg_pool_free(msg2);

    /* Same message at 6001ms (outside 5000ms window of first at 1000) */
    message_envelope_t *msg3 = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg3);
    strncpy(msg3->device_id, "dev-a", sizeof(msg3->device_id) - 1);
    set_payload(msg3, "hello");
    msg3->timestamp_ms = 6001;
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg3));
    msg_pool_free(msg3);

    dedup_teardown();
}

TEST_CASE("deduplicate ring buffer wraps around", "[deduplicate]")
{
    dedup_setup(60000);  /* large window so nothing expires */

    /* Fill the 32-entry ring buffer with unique messages */
    for (int i = 0; i < 32; i++) {
        message_envelope_t *msg = msg_pool_alloc(0);
        TEST_ASSERT_NOT_NULL(msg);
        snprintf(msg->device_id, sizeof(msg->device_id), "dev-%d", i);
        char payload[32];
        snprintf(payload, sizeof(payload), "{\"i\":%d}", i);
        set_payload(msg, payload);
        msg->timestamp_ms = (uint32_t)(1000 + i);
        TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg));
        msg_pool_free(msg);
    }

    /* Add one more -- this overwrites slot 0 (dev-0's entry) */
    message_envelope_t *msg_new = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg_new);
    strncpy(msg_new->device_id, "dev-extra", sizeof(msg_new->device_id) - 1);
    set_payload(msg_new, "{\"i\":99}");
    msg_new->timestamp_ms = 2000;
    TEST_ASSERT_EQUAL(ESP_OK, s_desc->process(s_ctx, msg_new));
    msg_pool_free(msg_new);

    /* Now re-send dev-0's original message -- it should pass since its
       slot was overwritten */
    message_envelope_t *msg_old = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(msg_old);
    strncpy(msg_old->device_id, "dev-0", sizeof(msg_old->device_id) - 1);
    set_payload(msg_old, "{\"i\":0}");
    msg_old->timestamp_ms = 3000;
    esp_err_t err = s_desc->process(s_ctx, msg_old);
    msg_pool_free(msg_old);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    dedup_teardown();
}
