/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "esp_err.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "message.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MODULE_REGISTRY_MAX 32

typedef enum {
    MODULE_INGRESS,
    MODULE_EGRESS,
    MODULE_FILTER,
    MODULE_TRANSFORM,
} module_type_t;

typedef struct {
    const char       *name;
    module_type_t     type;

    esp_err_t       (*init)(const cJSON *config, void **ctx);
    esp_err_t       (*process)(void *ctx, message_envelope_t *msg);
    esp_err_t       (*start)(void *ctx, QueueHandle_t out_queue);
    esp_err_t       (*send)(void *ctx, const message_envelope_t *msg);
    void            (*stop)(void *ctx);
} module_descriptor_t;

void module_registry_add(const module_descriptor_t *desc);

#define REGISTER_MODULE(desc) \
    __attribute__((constructor)) \
    static void _register_##desc(void) { \
        module_registry_add(&(desc)); \
    }

const module_descriptor_t *module_registry_find(const char *name, module_type_t type);
int                        module_registry_count(void);
void                       module_registry_dump(void);

#ifdef __cplusplus
}
#endif

static inline const char *module_type_str(module_type_t t)
{
    switch (t) {
        case MODULE_INGRESS:   return "ingress";
        case MODULE_EGRESS:    return "egress";
        case MODULE_FILTER:    return "filter";
        case MODULE_TRANSFORM: return "transform";
        default:               return "unknown";
    }
}
