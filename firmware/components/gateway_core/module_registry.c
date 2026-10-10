/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "module_registry.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "mod_reg";

static const module_descriptor_t *s_registry[MODULE_REGISTRY_MAX];
static int s_count;

void module_registry_add(const module_descriptor_t *desc)
{
    if (!desc || !desc->name) return;
    if (s_count >= MODULE_REGISTRY_MAX) {
        /* Can't use ESP_LOG in constructor - too early */
        return;
    }
    s_registry[s_count++] = desc;
}

int module_registry_count(void)
{
    return s_count;
}

const module_descriptor_t *module_registry_find(const char *name, module_type_t type)
{
    if (!name) return NULL;

    for (int i = 0; i < s_count; i++) {
        const module_descriptor_t *desc = s_registry[i];
        if (desc && desc->name && desc->type == type &&
            strcmp(desc->name, name) == 0) {
            return desc;
        }
    }
    return NULL;
}

void module_registry_dump(void)
{
    ESP_LOGI(TAG, "Registered modules: %d", s_count);

    for (int i = 0; i < s_count; i++) {
        const module_descriptor_t *desc = s_registry[i];
        if (desc && desc->name) {
            ESP_LOGI(TAG, "  [%s] %s  init=%c process=%c start=%c send=%c stop=%c",
                     module_type_str(desc->type),
                     desc->name,
                     desc->init    ? 'Y' : '-',
                     desc->process ? 'Y' : '-',
                     desc->start   ? 'Y' : '-',
                     desc->send    ? 'Y' : '-',
                     desc->stop    ? 'Y' : '-');
        }
    }
}
