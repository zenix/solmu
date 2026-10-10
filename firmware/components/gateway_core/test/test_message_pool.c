/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Message pool unit tests. Setup: msg_pool_init(). Teardown: none. */
#include "unity.h"
#include "message.h"
#include <string.h>

TEST_CASE("message pool init and single alloc/free", "[msg_pool]")
{
    TEST_ASSERT_EQUAL(ESP_OK, msg_pool_init());
    msg_pool_reset_stats();
    message_envelope_t *m = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(m);
    TEST_ASSERT_EQUAL(MSG_POOL_SIZE - 1, msg_pool_available());
    msg_pool_free(m);
    TEST_ASSERT_EQUAL(MSG_POOL_SIZE, msg_pool_available());
    msg_pool_stats_t st;
    msg_pool_get_stats(&st);
    TEST_ASSERT_EQUAL(1, st.alloc_count);
    TEST_ASSERT_EQUAL(1, st.free_count);
}

TEST_CASE("message pool exhaust then realloc after free", "[msg_pool]")
{
    msg_pool_init();
    msg_pool_reset_stats();
    message_envelope_t *ptrs[MSG_POOL_SIZE];
    for (int i = 0; i < MSG_POOL_SIZE; i++) {
        ptrs[i] = msg_pool_alloc(0);
        TEST_ASSERT_NOT_NULL(ptrs[i]);
    }
    TEST_ASSERT_EQUAL(0, msg_pool_available());
    /* One more alloc should fail (drop) */
    message_envelope_t *extra = msg_pool_alloc(0);
    TEST_ASSERT_NULL(extra);
    msg_pool_stats_t st;
    msg_pool_get_stats(&st);
    TEST_ASSERT_EQUAL(1, st.drop_qos0_count);
    /* Free one and realloc */
    msg_pool_free(ptrs[0]);
    ptrs[0] = msg_pool_alloc(0);
    TEST_ASSERT_NOT_NULL(ptrs[0]);
    /* Free all */
    for (int i = 0; i < MSG_POOL_SIZE; i++) {
        msg_pool_free(ptrs[i]);
    }
    TEST_ASSERT_EQUAL(MSG_POOL_SIZE, msg_pool_available());
}

TEST_CASE("message pool high watermark", "[msg_pool]")
{
    msg_pool_init();
    msg_pool_reset_stats();
    message_envelope_t *ptrs[8];
    for (int i = 0; i < 8; i++) {
        ptrs[i] = msg_pool_alloc(0);
        TEST_ASSERT_NOT_NULL(ptrs[i]);
    }
    msg_pool_stats_t st;
    msg_pool_get_stats(&st);
    TEST_ASSERT_GREATER_OR_EQUAL(8, st.high_watermark);
    for (int i = 0; i < 8; i++) {
        msg_pool_free(ptrs[i]);
    }
}
