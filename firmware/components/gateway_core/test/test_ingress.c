/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Mock ingress for pipeline_router integration tests. Pushes messages to pipeline queue when test calls test_ingress_push_message(). */
#include "module_registry.h"
#include "message.h"
#include "cJSON.h"
#include <string.h>

static QueueHandle_t s_queue;

static esp_err_t test_ingress_init(const cJSON *config, void **ctx)
{
    (void)config;
    (void)ctx;
    return ESP_OK;
}

static esp_err_t test_ingress_start(void *ctx, QueueHandle_t out_queue)
{
    (void)ctx;
    s_queue = out_queue;
    return ESP_OK;
}

static void test_ingress_stop(void *ctx)
{
    (void)ctx;
    s_queue = NULL;
}

static const module_descriptor_t test_ingress_descriptor = {
    .name  = "test_ingress",
    .type  = MODULE_INGRESS,
    .init  = test_ingress_init,
    .start = test_ingress_start,
    .stop  = test_ingress_stop,
};

void test_ingress_register(void)
{
    module_registry_add(&test_ingress_descriptor);
}

void test_ingress_push_message(const char *payload, const char *topic)
{
    if (!s_queue) return;
    message_envelope_t *msg = msg_pool_alloc(0);
    if (!msg) return;
    size_t len = strlen(payload);
    if (len > MSG_PAYLOAD_MAX) len = MSG_PAYLOAD_MAX;
    memcpy(msg->payload, payload, len);
    msg->payload_len = (uint16_t)len;
    if (topic) {
        strncpy(msg->topic, topic, sizeof(msg->topic) - 1);
    }
    msg->timestamp_ms = 0;
    strncpy(msg->source_id, "test_ingress", sizeof(msg->source_id) - 1);
    xQueueSend(s_queue, &msg, pdMS_TO_TICKS(100));
}
