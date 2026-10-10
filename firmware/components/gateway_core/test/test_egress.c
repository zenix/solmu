/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Mock egress for pipeline_router integration tests. Stores received messages for test assertions. */
#include "module_registry.h"
#include "message.h"
#include <string.h>

#define TEST_EGRESS_MAX 8

typedef struct {
    char topic[64];
    char payload[MSG_PAYLOAD_MAX];
    uint16_t payload_len;
} test_egress_entry_t;

static test_egress_entry_t s_received[TEST_EGRESS_MAX];
static int s_count;

static esp_err_t test_egress_init(const cJSON *config, void **ctx)
{
    (void)config;
    (void)ctx;
    return ESP_OK;
}

static esp_err_t test_egress_send(void *ctx, const message_envelope_t *msg)
{
    (void)ctx;
    if (s_count >= TEST_EGRESS_MAX) return ESP_OK;
    test_egress_entry_t *e = &s_received[s_count];
    strncpy(e->topic, msg->topic, sizeof(e->topic) - 1);
    size_t len = msg->payload_len < MSG_PAYLOAD_MAX ? msg->payload_len : MSG_PAYLOAD_MAX;
    memcpy(e->payload, msg->payload, len);
    e->payload[len] = '\0';
    e->payload_len = (uint16_t)len;
    s_count++;
    return ESP_OK;
}

static void test_egress_stop(void *ctx)
{
    (void)ctx;
}

static const module_descriptor_t test_egress_descriptor = {
    .name  = "test_egress",
    .type  = MODULE_EGRESS,
    .init  = test_egress_init,
    .send  = test_egress_send,
    .stop  = test_egress_stop,
};

void test_egress_register(void)
{
    module_registry_add(&test_egress_descriptor);
}

void test_egress_clear(void)
{
    s_count = 0;
    memset(s_received, 0, sizeof(s_received));
}

int test_egress_get_count(void)
{
    return s_count;
}

const char *test_egress_get_payload(int index)
{
    if (index < 0 || index >= s_count) return NULL;
    return s_received[index].payload;
}
