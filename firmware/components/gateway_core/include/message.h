/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#ifdef CONFIG_MSG_PAYLOAD_MAX
#define MSG_PAYLOAD_MAX CONFIG_MSG_PAYLOAD_MAX
#else
#define MSG_PAYLOAD_MAX 512
#endif

#ifdef CONFIG_MSG_POOL_SIZE
#define MSG_POOL_SIZE CONFIG_MSG_POOL_SIZE
#else
#define MSG_POOL_SIZE 32
#endif

#ifdef CONFIG_BACKPRESSURE_MS
#define BACKPRESSURE_MS CONFIG_BACKPRESSURE_MS
#else
#define BACKPRESSURE_MS 500
#endif

#define MSG_FLAG_NEEDS_SIGN  (1 << 0)
#define MSG_FLAG_SIGNED      (1 << 1)

#define DEV_FLAG_AUTHENTICATED (1 << 0)
#define DEV_FLAG_KNOWN_DEVICE  (1 << 1)

typedef struct {
    char      topic[64];
    uint8_t   payload[MSG_PAYLOAD_MAX];
    uint16_t  payload_len;
    uint32_t  timestamp_ms;
    uint8_t   qos;
    uint8_t   flags;
    char      source_id[16];
    char      pipeline_id[16];
    char      device_id[32];
    uint8_t   device_flags;
    bool      _in_use;
} message_envelope_t;

typedef struct {
    uint32_t alloc_count;
    uint32_t free_count;
    uint32_t drop_qos0_count;
    uint32_t drop_qos1_count;
    uint32_t backpressure_count;
    uint32_t high_watermark;
} msg_pool_stats_t;

esp_err_t            msg_pool_init(void);
message_envelope_t  *msg_pool_alloc(uint8_t qos);
void                 msg_pool_free(message_envelope_t *msg);
uint32_t             msg_pool_available(void);
void                 msg_pool_get_stats(msg_pool_stats_t *stats);
void                 msg_pool_reset_stats(void);

/**
 * @brief Validate a device_id string for safe use in MQTT topics.
 *
 * Rejects MQTT wildcard characters (+, #) and empty strings.
 * Returns true if the device_id is safe.
 */
static inline bool msg_device_id_valid(const char *id)
{
    if (!id || id[0] == '\0') return false;
    for (const char *p = id; *p; p++) {
        if (*p == '+' || *p == '#') return false;
    }
    return true;
}
