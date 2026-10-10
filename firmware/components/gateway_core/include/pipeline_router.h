/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "esp_err.h"
#include "cJSON.h"
#include "message.h"
#include "module_registry.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#ifdef CONFIG_MAX_PIPELINES
#define MAX_PIPELINES CONFIG_MAX_PIPELINES
#else
#define MAX_PIPELINES 8
#endif

#ifdef CONFIG_MAX_STAGES_PER_PIPELINE
#define MAX_STAGES_PER_PIPELINE CONFIG_MAX_STAGES_PER_PIPELINE
#else
#define MAX_STAGES_PER_PIPELINE 8
#endif

#ifdef CONFIG_MAX_EGRESS_PER_PIPELINE
#define MAX_EGRESS_PER_PIPELINE CONFIG_MAX_EGRESS_PER_PIPELINE
#else
#define MAX_EGRESS_PER_PIPELINE 4
#endif

typedef enum {
    PIPELINE_EXEC_DEDICATED,
    PIPELINE_EXEC_SHARED,
} pipeline_exec_mode_t;

typedef enum {
    PIPELINE_STATE_STOPPED,
    PIPELINE_STATE_INITIALIZED,
    PIPELINE_STATE_RUNNING,
} pipeline_state_t;

typedef struct {
    const module_descriptor_t *descriptor;
    void                      *ctx;
    cJSON                     *config;
} stage_instance_t;

typedef struct {
    char                  id[16];
    pipeline_exec_mode_t  exec_mode;
    pipeline_state_t      state;

    /* Ingress */
    const module_descriptor_t *ingress_desc;
    void                      *ingress_ctx;
    cJSON                     *ingress_config;

    /* Default stages (filters + transforms) */
    stage_instance_t      stages[MAX_STAGES_PER_PIPELINE];
    int                   stage_count;

    /* Egress (fan-out) */
    stage_instance_t      egress[MAX_EGRESS_PER_PIPELINE];
    int                   egress_count;

    /* Runtime */
    QueueHandle_t         queue;
    TaskHandle_t          task;
    uint32_t              msg_processed;
} pipeline_t;

esp_err_t pipeline_router_init(const cJSON *config);
esp_err_t pipeline_router_start(void);
esp_err_t pipeline_router_stop(void);
esp_err_t pipeline_router_reload(const cJSON *new_config);
int       pipeline_router_count(void);
void      pipeline_router_dump_status(void);

esp_err_t pipeline_process_message(pipeline_t *p, message_envelope_t *msg);
