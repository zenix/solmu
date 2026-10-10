/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Dead-letter queue unit tests. Setup: dlq_init(). Teardown: none. */
#include "unity.h"
#include "dead_letter.h"
#include "message.h"
#include <string.h>

TEST_CASE("DLQ push and count", "[dlq]")
{
    TEST_ASSERT_EQUAL(ESP_OK, dlq_init());
    dlq_clear();
    message_envelope_t msg = { 0 };
    strncpy(msg.topic, "test/topic", sizeof(msg.topic) - 1);
    strncpy(msg.device_id, "dev1", sizeof(msg.device_id) - 1);
    msg.payload_len = 4;
    msg.timestamp_ms = 1000;

    TEST_ASSERT_EQUAL(ESP_OK, dlq_push(&msg, DLQ_REASON_FILTERED, 0));
    TEST_ASSERT_EQUAL(1, dlq_count());
    TEST_ASSERT_EQUAL(ESP_OK, dlq_push(&msg, DLQ_REASON_AUTH_FAILED, 1));
    TEST_ASSERT_EQUAL(2, dlq_count());
}

TEST_CASE("DLQ peek oldest first", "[dlq]")
{
    dlq_init();
    dlq_clear();
    message_envelope_t msg = { 0 };
    strncpy(msg.topic, "a", sizeof(msg.topic) - 1);
    dlq_push(&msg, DLQ_REASON_FILTERED, 0);
    strncpy(msg.topic, "b", sizeof(msg.topic) - 1);
    dlq_push(&msg, DLQ_REASON_FILTERED, 0);
    strncpy(msg.topic, "c", sizeof(msg.topic) - 1);
    dlq_push(&msg, DLQ_REASON_FILTERED, 0);

    const dlq_entry_t *e0 = dlq_peek(0);
    const dlq_entry_t *e1 = dlq_peek(1);
    const dlq_entry_t *e2 = dlq_peek(2);
    TEST_ASSERT_NOT_NULL(e0);
    TEST_ASSERT_NOT_NULL(e1);
    TEST_ASSERT_NOT_NULL(e2);
    TEST_ASSERT_EQUAL_STRING("a", e0->topic);
    TEST_ASSERT_EQUAL_STRING("b", e1->topic);
    TEST_ASSERT_EQUAL_STRING("c", e2->topic);
    TEST_ASSERT_NULL(dlq_peek(3));
}

TEST_CASE("DLQ overflow overwrites oldest", "[dlq]")
{
    dlq_init();
    dlq_clear();
    message_envelope_t msg = { 0 };
    for (int i = 0; i < DLQ_SIZE + 2; i++) {
        snprintf(msg.topic, sizeof(msg.topic), "t%d", i);
        dlq_push(&msg, DLQ_REASON_FILTERED, 0);
    }
    TEST_ASSERT_EQUAL(DLQ_SIZE, dlq_count());
    dlq_stats_t st;
    dlq_get_stats(&st);
    TEST_ASSERT_GREATER_OR_EQUAL(2, st.overflow_count);
}

TEST_CASE("DLQ clear", "[dlq]")
{
    dlq_init();
    dlq_clear();
    message_envelope_t msg = { 0 };
    dlq_push(&msg, DLQ_REASON_FILTERED, 0);
    TEST_ASSERT_EQUAL(1, dlq_count());
    dlq_clear();
    TEST_ASSERT_EQUAL(0, dlq_count());
    TEST_ASSERT_NULL(dlq_peek(0));
}
