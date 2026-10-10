/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "pipeline_router.h"
#include "device_registry.h"
#include "dead_letter.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "router";

static pipeline_t  s_pipelines[MAX_PIPELINES];
static int         s_pipeline_count;
static TaskHandle_t s_shared_task;
/* volatile: read by pipeline_task / shared_executor_task from a different
 * context than the writer (pipeline_router_stop).  Without volatile the
 * compiler is free to hoist the load into a register, making the loop spin
 * forever or never observe the stop signal. */
static volatile bool s_running;

/* ---------- Stage resolution ---------- */

static esp_err_t init_stage(const cJSON *stage_json, stage_instance_t *out)
{
    const cJSON *type_j = cJSON_GetObjectItem(stage_json, "type");
    const cJSON *name_j = cJSON_GetObjectItem(stage_json, "name");
    const cJSON *cfg_j  = cJSON_GetObjectItem(stage_json, "config");

    if (!cJSON_IsString(type_j) || !cJSON_IsString(name_j)) {
        return ESP_ERR_INVALID_ARG;
    }

    module_type_t mt;
    if (strcmp(type_j->valuestring, "filter") == 0)         mt = MODULE_FILTER;
    else if (strcmp(type_j->valuestring, "transform") == 0) mt = MODULE_TRANSFORM;
    else return ESP_ERR_INVALID_ARG;

    const module_descriptor_t *desc = module_registry_find(name_j->valuestring, mt);
    if (!desc) {
        ESP_LOGE(TAG, "Module '%s' (type %s) not found in registry",
                 name_j->valuestring, type_j->valuestring);
        return ESP_ERR_NOT_FOUND;
    }

    out->descriptor = desc;
    out->config = cfg_j ? cJSON_Duplicate(cfg_j, true) : NULL;
    out->ctx = NULL;

    if (desc->init) {
        esp_err_t err = desc->init(out->config, &out->ctx);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Module '%s' init failed: %s", desc->name, esp_err_to_name(err));
            if (out->config) { cJSON_Delete(out->config); out->config = NULL; }
            return err;
        }
    }

    return ESP_OK;
}

static void stop_stage(stage_instance_t *s)
{
    if (s->descriptor && s->descriptor->stop) {
        s->descriptor->stop(s->ctx);
    }
    if (s->config) {
        cJSON_Delete(s->config);
    }
    memset(s, 0, sizeof(*s));
}

/* ---------- Pipeline task ---------- */

static void pipeline_task(void *arg)
{
    pipeline_t *p = (pipeline_t *)arg;
    message_envelope_t *msg;

    ESP_LOGI(TAG, "Pipeline '%s' task started (dedicated)", p->id);

    while (s_running) {
        if (xQueueReceive(p->queue, &msg, pdMS_TO_TICKS(100)) == pdTRUE) {
            pipeline_process_message(p, msg);
            msg_pool_free(msg);
        }
    }

    ESP_LOGI(TAG, "Pipeline '%s' task exiting", p->id);
    vTaskDelete(NULL);
}

static void shared_executor_task(void *arg)
{
    ESP_LOGI(TAG, "Shared executor task started");

    while (s_running) {
        bool did_work = false;
        for (int i = 0; i < s_pipeline_count; i++) {
            pipeline_t *p = &s_pipelines[i];
            if (p->exec_mode != PIPELINE_EXEC_SHARED || p->state != PIPELINE_STATE_RUNNING) {
                continue;
            }

            message_envelope_t *msg;
            if (xQueueReceive(p->queue, &msg, 0) == pdTRUE) {
                pipeline_process_message(p, msg);
                msg_pool_free(msg);
                did_work = true;
            }
        }

        if (!did_work) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }

    ESP_LOGI(TAG, "Shared executor task exiting");
    vTaskDelete(NULL);
}

/* ---------- Message processing ---------- */

esp_err_t pipeline_process_message(pipeline_t *p, message_envelope_t *msg)
{
    /* Resolve stages: check device-specific overrides first */
    const device_entry_t *dev = NULL;
    if (msg->device_id[0] != '\0') {
        dev = device_registry_find(msg->device_id);
    }

    stage_instance_t  temp_stages[MAX_STAGES_PER_PIPELINE];
    int               temp_stage_count = 0;
    bool              using_device_stages = false;

    if (dev && dev->stages) {
        /* Device has custom stages — init them on the fly */
        using_device_stages = true;
        const cJSON *stage_j;
        cJSON_ArrayForEach(stage_j, dev->stages) {
            if (temp_stage_count >= MAX_STAGES_PER_PIPELINE) break;
            if (init_stage(stage_j, &temp_stages[temp_stage_count]) == ESP_OK) {
                temp_stage_count++;
            }
        }
    }

    stage_instance_t *stages = using_device_stages ? temp_stages : p->stages;
    int stage_count = using_device_stages ? temp_stage_count : p->stage_count;

    /* Run stages in sequence */
    for (int i = 0; i < stage_count; i++) {
        if (!stages[i].descriptor || !stages[i].descriptor->process) continue;

        esp_err_t err = stages[i].descriptor->process(stages[i].ctx, msg);
        if (err == ESP_ERR_NOT_FOUND) {
            /* Filter rejected */
            dlq_push(msg, DLQ_REASON_FILTERED, 0);
            ESP_LOGI(TAG, "Filter '%s' rejected, message to DLQ (dlq_count=%d)",
                     stages[i].descriptor->name, dlq_count());
            goto cleanup;
        } else if (err != ESP_OK) {
            ESP_LOGW(TAG, "Stage '%s' error: %s",
                     stages[i].descriptor->name, esp_err_to_name(err));
            dlq_push(msg, DLQ_REASON_STAGE_ERROR, 0);
            goto cleanup;
        }
    }

    /* Fan-out to all egress targets */
    for (int e = 0; e < p->egress_count; e++) {
        if (!p->egress[e].descriptor) continue;

        esp_err_t err = ESP_FAIL;
        if (p->egress[e].descriptor->send) {
            err = p->egress[e].descriptor->send(p->egress[e].ctx, msg);
        } else if (p->egress[e].descriptor->process) {
            err = p->egress[e].descriptor->process(p->egress[e].ctx, msg);
        }

        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Egress '%s' failed: %s",
                     p->egress[e].descriptor->name, esp_err_to_name(err));
            dlq_push(msg, DLQ_REASON_EGRESS_FAILED, 1);
        }
    }

    p->msg_processed++;

cleanup:
    if (using_device_stages) {
        for (int i = 0; i < temp_stage_count; i++) {
            stop_stage(&temp_stages[i]);
        }
    }
    return ESP_OK;
}

/* ---------- Pipeline init from JSON ---------- */

static esp_err_t parse_pipeline(const cJSON *pipe_json, pipeline_t *p)
{
    memset(p, 0, sizeof(*p));

    const cJSON *id = cJSON_GetObjectItem(pipe_json, "id");
    if (!cJSON_IsString(id)) return ESP_ERR_INVALID_ARG;
    strlcpy(p->id, id->valuestring, sizeof(p->id));

    /* Execution mode */
    const cJSON *exec = cJSON_GetObjectItem(pipe_json, "exec");
    if (cJSON_IsString(exec) && strcmp(exec->valuestring, "shared") == 0) {
        p->exec_mode = PIPELINE_EXEC_SHARED;
    } else {
        p->exec_mode = PIPELINE_EXEC_DEDICATED;
    }

    /* Ingress */
    const cJSON *ingress = cJSON_GetObjectItem(pipe_json, "ingress");
    if (cJSON_IsObject(ingress)) {
        const cJSON *itype = cJSON_GetObjectItem(ingress, "type");
        const cJSON *icfg  = cJSON_GetObjectItem(ingress, "config");

        if (cJSON_IsString(itype)) {
            p->ingress_desc = module_registry_find(itype->valuestring, MODULE_INGRESS);
            if (!p->ingress_desc) {
                ESP_LOGE(TAG, "Ingress module '%s' not found", itype->valuestring);
                return ESP_ERR_NOT_FOUND;
            }
            p->ingress_config = icfg ? cJSON_Duplicate(icfg, true) : NULL;
        }
    }

    /* Default stages */
    const cJSON *stages = cJSON_GetObjectItem(pipe_json, "stages");
    if (cJSON_IsArray(stages)) {
        const cJSON *stage_j;
        cJSON_ArrayForEach(stage_j, stages) {
            if (p->stage_count >= MAX_STAGES_PER_PIPELINE) break;
            esp_err_t err = init_stage(stage_j, &p->stages[p->stage_count]);
            if (err == ESP_OK) {
                p->stage_count++;
            }
        }
    }

    /* Egress (fan-out array) */
    const cJSON *egress = cJSON_GetObjectItem(pipe_json, "egress");
    if (cJSON_IsArray(egress)) {
        const cJSON *eg_j;
        cJSON_ArrayForEach(eg_j, egress) {
            if (p->egress_count >= MAX_EGRESS_PER_PIPELINE) break;

            const cJSON *etype = cJSON_GetObjectItem(eg_j, "type");
            const cJSON *ecfg  = cJSON_GetObjectItem(eg_j, "config");

            if (!cJSON_IsString(etype)) continue;

            const module_descriptor_t *edesc = module_registry_find(
                etype->valuestring, MODULE_EGRESS);
            if (!edesc) {
                ESP_LOGW(TAG, "Egress module '%s' not found, skipping",
                         etype->valuestring);
                continue;
            }

            stage_instance_t *ei = &p->egress[p->egress_count];
            ei->descriptor = edesc;
            ei->config = ecfg ? cJSON_Duplicate(ecfg, true) : NULL;
            ei->ctx = NULL;

            if (edesc->init) {
                esp_err_t err = edesc->init(ei->config, &ei->ctx);
                if (err != ESP_OK) {
                    ESP_LOGE(TAG, "Egress '%s' init failed", edesc->name);
                    if (ei->config) cJSON_Delete(ei->config);
                    memset(ei, 0, sizeof(*ei));
                    continue;
                }
            }

            p->egress_count++;
        }
    }

    return ESP_OK;
}

static void stop_pipeline(pipeline_t *p)
{
    if (p->state == PIPELINE_STATE_STOPPED) return;

    ESP_LOGI(TAG, "Stopping pipeline '%s'", p->id);

    /* Stop ingress */
    if (p->ingress_desc && p->ingress_desc->stop) {
        p->ingress_desc->stop(p->ingress_ctx);
    }
    if (p->ingress_config) {
        cJSON_Delete(p->ingress_config);
    }

    /* Stop stages */
    for (int i = 0; i < p->stage_count; i++) {
        stop_stage(&p->stages[i]);
    }

    /* Stop egress */
    for (int i = 0; i < p->egress_count; i++) {
        stop_stage(&p->egress[i]);
    }

    /* Delete task */
    if (p->task) {
        /* Task deletes itself when s_running is false */
        p->task = NULL;
    }

    if (p->queue) {
        vQueueDelete(p->queue);
        p->queue = NULL;
    }

    p->state = PIPELINE_STATE_STOPPED;
}

/* ---------- Public API ---------- */

esp_err_t pipeline_router_init(const cJSON *config)
{
    if (!config) return ESP_ERR_INVALID_ARG;

    s_pipeline_count = 0;
    memset(s_pipelines, 0, sizeof(s_pipelines));

    /* Load devices into device registry */
    const cJSON *devices = cJSON_GetObjectItem(config, "devices");
    if (cJSON_IsArray(devices)) {
        device_registry_load_from_json(devices);
    }

    /* Parse pipelines */
    const cJSON *pipelines = cJSON_GetObjectItem(config, "pipelines");
    if (!cJSON_IsArray(pipelines)) {
        ESP_LOGW(TAG, "No pipelines defined in config");
        return ESP_OK;
    }

    const cJSON *pipe_j;
    cJSON_ArrayForEach(pipe_j, pipelines) {
        if (s_pipeline_count >= MAX_PIPELINES) {
            ESP_LOGW(TAG, "Max pipelines (%d) reached", MAX_PIPELINES);
            break;
        }

        pipeline_t *p = &s_pipelines[s_pipeline_count];
        esp_err_t err = parse_pipeline(pipe_j, p);
        if (err == ESP_OK) {
            p->state = PIPELINE_STATE_INITIALIZED;
            ESP_LOGI(TAG, "Pipeline '%s' initialized: exec=%s stages=%d egress=%d",
                     p->id,
                     p->exec_mode == PIPELINE_EXEC_DEDICATED ? "dedicated" : "shared",
                     p->stage_count, p->egress_count);
            s_pipeline_count++;
        } else {
            ESP_LOGE(TAG, "Failed to parse pipeline: %s", esp_err_to_name(err));
        }
    }

    ESP_LOGI(TAG, "Router initialized: %d pipelines", s_pipeline_count);
    return ESP_OK;
}

esp_err_t pipeline_router_start(void)
{
    s_running = true;
    bool need_shared_executor = false;

    for (int i = 0; i < s_pipeline_count; i++) {
        pipeline_t *p = &s_pipelines[i];
        if (p->state != PIPELINE_STATE_INITIALIZED) continue;

        p->queue = xQueueCreate(MSG_POOL_SIZE / 2, sizeof(message_envelope_t *));
        if (!p->queue) {
            ESP_LOGE(TAG, "Failed to create queue for pipeline '%s'", p->id);
            continue;
        }

        /* Init and start ingress */
        if (p->ingress_desc) {
            if (p->ingress_desc->init) {
                esp_err_t err = p->ingress_desc->init(p->ingress_config, &p->ingress_ctx);
                if (err != ESP_OK) {
                    ESP_LOGE(TAG, "Ingress '%s' init failed", p->ingress_desc->name);
                    if (p->ingress_config) {
                        cJSON_Delete(p->ingress_config);
                        p->ingress_config = NULL;
                    }
                    continue;
                }
            }
            if (p->ingress_desc->start) {
                p->ingress_desc->start(p->ingress_ctx, p->queue);
            }
        }

        /* Start egress modules that need start() */
        for (int e = 0; e < p->egress_count; e++) {
            if (p->egress[e].descriptor && p->egress[e].descriptor->start) {
                p->egress[e].descriptor->start(p->egress[e].ctx, NULL);
            }
        }

        if (p->exec_mode == PIPELINE_EXEC_DEDICATED) {
            char task_name[24];
            snprintf(task_name, sizeof(task_name), "pipe_%s", p->id);
            BaseType_t ret = xTaskCreate(pipeline_task, task_name,
                                         8192, p, 4, &p->task);
            if (ret != pdPASS) {
                ESP_LOGE(TAG, "Failed to create task for pipeline '%s'", p->id);
                continue;
            }
        } else {
            need_shared_executor = true;
        }

        p->state = PIPELINE_STATE_RUNNING;
        ESP_LOGI(TAG, "Pipeline '%s' running", p->id);
    }

    if (need_shared_executor && !s_shared_task) {
        BaseType_t ret = xTaskCreate(shared_executor_task, "pipe_shared",
                                     4096, NULL, 4, &s_shared_task);
        if (ret != pdPASS) {
            ESP_LOGE(TAG, "Failed to create shared executor task");
        }
    }

    return ESP_OK;
}

esp_err_t pipeline_router_stop(void)
{
    s_running = false;
    vTaskDelay(pdMS_TO_TICKS(200));

    for (int i = 0; i < s_pipeline_count; i++) {
        stop_pipeline(&s_pipelines[i]);
    }

    s_shared_task = NULL;
    s_pipeline_count = 0;
    ESP_LOGI(TAG, "All pipelines stopped");
    return ESP_OK;
}

esp_err_t pipeline_router_reload(const cJSON *new_config)
{
    ESP_LOGI(TAG, "Reloading pipeline configuration...");

    esp_err_t err = pipeline_router_stop();
    if (err != ESP_OK) return err;

    return pipeline_router_init(new_config);
}

int pipeline_router_count(void)
{
    return s_pipeline_count;
}

void pipeline_router_dump_status(void)
{
    ESP_LOGI(TAG, "=== Pipeline Router Status ===");
    ESP_LOGI(TAG, "Pipelines: %d, Running: %s", s_pipeline_count, s_running ? "yes" : "no");

    for (int i = 0; i < s_pipeline_count; i++) {
        pipeline_t *p = &s_pipelines[i];
        ESP_LOGI(TAG, "  [%d] '%s': state=%d exec=%s stages=%d egress=%d msgs=%lu",
                 i, p->id, p->state,
                 p->exec_mode == PIPELINE_EXEC_DEDICATED ? "dedicated" : "shared",
                 p->stage_count, p->egress_count,
                 (unsigned long)p->msg_processed);
    }
}
