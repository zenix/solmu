/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "message.h"

#ifdef CONFIG_DLQ_SIZE
#define DLQ_SIZE CONFIG_DLQ_SIZE
#else
#define DLQ_SIZE 16
#endif

typedef enum {
    DLQ_REASON_AUTH_FAILED,
    DLQ_REASON_FILTERED,
    DLQ_REASON_EGRESS_FAILED,
    DLQ_REASON_POOL_FULL,
    DLQ_REASON_STAGE_ERROR,
} dlq_reason_t;

typedef struct {
    char        topic[64];
    char        device_id[32];
    char        pipeline_id[16];
    char        source_id[16];
    uint32_t    timestamp_ms;
    dlq_reason_t reason;
    uint8_t     retry_count;
    uint16_t    payload_len;
    uint8_t     payload_head[64];   /* first 64 bytes of payload for diagnostics */
} dlq_entry_t;

typedef struct {
    uint32_t total_entries;
    uint32_t overflow_count;
    uint32_t counts_by_reason[5];
} dlq_stats_t;

esp_err_t         dlq_init(void);
esp_err_t         dlq_push(const message_envelope_t *msg, dlq_reason_t reason,
                           uint8_t retry_count);
int               dlq_count(void);
const dlq_entry_t *dlq_peek(int index);
void              dlq_clear(void);
void              dlq_get_stats(dlq_stats_t *stats);
void              dlq_dump_serial(void);

static inline const char *dlq_reason_str(dlq_reason_t r)
{
    switch (r) {
        case DLQ_REASON_AUTH_FAILED:   return "AUTH_FAILED";
        case DLQ_REASON_FILTERED:      return "FILTERED";
        case DLQ_REASON_EGRESS_FAILED: return "EGRESS_FAILED";
        case DLQ_REASON_POOL_FULL:     return "POOL_FULL";
        case DLQ_REASON_STAGE_ERROR:   return "STAGE_ERROR";
        default:                       return "UNKNOWN";
    }
}
