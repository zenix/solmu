/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "cJSON.h"

#ifdef CONFIG_DEVICE_REGISTRY_MAX
#define DEVICE_REGISTRY_MAX CONFIG_DEVICE_REGISTRY_MAX
#else
#define DEVICE_REGISTRY_MAX 32
#endif

typedef struct {
    char      id[32];
    char      label[48];
    char      hw_addr[18];   /* "AA:BB:CC:DD:EE:FF\0" — hardware address (e.g. BLE MAC) */
    char      tags[128];
    bool      enabled;
    uint32_t  last_seen_ms;
    uint32_t  msg_count;

    /* Per-device custom stages (JSON array), NULL if not overridden */
    cJSON    *stages;
} device_entry_t;

esp_err_t              device_registry_init(void);
esp_err_t              device_registry_load_from_json(const cJSON *devices_array);
const device_entry_t  *device_registry_find(const char *device_id);
const device_entry_t  *device_registry_find_by_hw_addr(const char *hw_addr);
void                   device_registry_update_seen(const char *device_id);
int                    device_registry_count(void);
const device_entry_t  *device_registry_get_all(int *out_count);
void                   device_registry_clear(void);
