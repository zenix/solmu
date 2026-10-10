/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "device_registry.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <string.h>
#include <strings.h>

static const char *TAG = "dev_reg";

static device_entry_t  s_devices[DEVICE_REGISTRY_MAX];
static int             s_device_count;
static SemaphoreHandle_t s_mutex;
static bool            s_initialized;

esp_err_t device_registry_init(void)
{
    if (s_initialized) return ESP_OK;

    s_mutex = xSemaphoreCreateMutex();
    if (!s_mutex) return ESP_ERR_NO_MEM;

    memset(s_devices, 0, sizeof(s_devices));
    s_device_count = 0;
    s_initialized = true;

    ESP_LOGI(TAG, "Device registry initialized (max %d)", DEVICE_REGISTRY_MAX);
    return ESP_OK;
}

esp_err_t device_registry_load_from_json(const cJSON *devices_array)
{
    if (!cJSON_IsArray(devices_array)) {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(s_mutex, portMAX_DELAY);

    /* Clear existing entries */
    for (int i = 0; i < s_device_count; i++) {
        if (s_devices[i].stages) {
            cJSON_Delete(s_devices[i].stages);
            s_devices[i].stages = NULL;
        }
    }
    memset(s_devices, 0, sizeof(s_devices));
    s_device_count = 0;

    const cJSON *dev_json;
    cJSON_ArrayForEach(dev_json, devices_array) {
        if (s_device_count >= DEVICE_REGISTRY_MAX) {
            ESP_LOGW(TAG, "Device registry full, ignoring remaining entries");
            break;
        }

        device_entry_t *dev = &s_devices[s_device_count];

        const cJSON *id = cJSON_GetObjectItem(dev_json, "id");
        if (!cJSON_IsString(id)) continue;
        strlcpy(dev->id, id->valuestring, sizeof(dev->id));

        const cJSON *label = cJSON_GetObjectItem(dev_json, "label");
        if (cJSON_IsString(label)) {
            strlcpy(dev->label, label->valuestring, sizeof(dev->label));
        }

        /* "auth" key is ignored — auth is now per-ingress, not per-device */

        const cJSON *tags = cJSON_GetObjectItem(dev_json, "tags");
        if (cJSON_IsString(tags)) {
            strlcpy(dev->tags, tags->valuestring, sizeof(dev->tags));
        } else if (tags) {
            char *tags_str = cJSON_PrintUnformatted(tags);
            if (tags_str) {
                strlcpy(dev->tags, tags_str, sizeof(dev->tags));
                cJSON_free(tags_str);
            }
        }

        const cJSON *hw_addr = cJSON_GetObjectItem(dev_json, "hw_addr");
        if (cJSON_IsString(hw_addr)) {
            strlcpy(dev->hw_addr, hw_addr->valuestring, sizeof(dev->hw_addr));
        }

        const cJSON *stages = cJSON_GetObjectItem(dev_json, "stages");
        if (cJSON_IsArray(stages)) {
            dev->stages = cJSON_Duplicate(stages, true);
        }

        dev->enabled = true;
        dev->last_seen_ms = 0;
        dev->msg_count = 0;

        ESP_LOGI(TAG, "Registered device '%s' stages=%s",
                 dev->id, dev->stages ? "custom" : "default");

        s_device_count++;
    }

    xSemaphoreGive(s_mutex);

    ESP_LOGI(TAG, "Loaded %d devices from config", s_device_count);
    return ESP_OK;
}

const device_entry_t *device_registry_find(const char *device_id)
{
    if (!device_id || !s_initialized) return NULL;

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const device_entry_t *found = NULL;

    for (int i = 0; i < s_device_count; i++) {
        if (s_devices[i].enabled && strcmp(s_devices[i].id, device_id) == 0) {
            found = &s_devices[i];
            break;
        }
    }

    xSemaphoreGive(s_mutex);
    return found;
}

const device_entry_t *device_registry_find_by_hw_addr(const char *hw_addr)
{
    if (!hw_addr || !s_initialized) return NULL;

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    const device_entry_t *found = NULL;

    for (int i = 0; i < s_device_count; i++) {
        if (s_devices[i].enabled && s_devices[i].hw_addr[0] != '\0' &&
            strcasecmp(s_devices[i].hw_addr, hw_addr) == 0) {
            found = &s_devices[i];
            break;
        }
    }

    xSemaphoreGive(s_mutex);
    return found;
}

void device_registry_update_seen(const char *device_id)
{
    if (!device_id || !s_initialized) return;

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    for (int i = 0; i < s_device_count; i++) {
        if (strcmp(s_devices[i].id, device_id) == 0) {
            s_devices[i].last_seen_ms = xTaskGetTickCount() * portTICK_PERIOD_MS;
            s_devices[i].msg_count++;
            break;
        }
    }
    xSemaphoreGive(s_mutex);
}

int device_registry_count(void)
{
    if (!s_initialized) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    int count = s_device_count;
    xSemaphoreGive(s_mutex);
    return count;
}

const device_entry_t *device_registry_get_all(int *out_count)
{
    if (!s_initialized) {
        if (out_count) *out_count = 0;
        return NULL;
    }
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (out_count) *out_count = s_device_count;
    const device_entry_t *devs = s_devices;
    xSemaphoreGive(s_mutex);
    return devs;
}

void device_registry_clear(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    for (int i = 0; i < s_device_count; i++) {
        if (s_devices[i].stages) {
            cJSON_Delete(s_devices[i].stages);
            s_devices[i].stages = NULL;
        }
    }
    memset(s_devices, 0, sizeof(s_devices));
    s_device_count = 0;
    xSemaphoreGive(s_mutex);
}
