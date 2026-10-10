/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "module_registry.h"
#include "message.h"
#include "esp_log.h"
#include "esp_adc/adc_oneshot.h"
#include "driver/gpio.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "gpio_adc";

typedef struct {
    int           adc_channel;
    int           adc_unit;
    uint32_t      sample_ms;
    char          device_id[32];
    char          field_name[32];
    QueueHandle_t out_queue;
    TimerHandle_t timer;
    adc_oneshot_unit_handle_t adc_handle;
} gpio_adc_ctx_t;

static void sample_timer_cb(TimerHandle_t timer)
{
    gpio_adc_ctx_t *c = (gpio_adc_ctx_t *)pvTimerGetTimerID(timer);

    int raw = 0;
    esp_err_t err = adc_oneshot_read(c->adc_handle, c->adc_channel, &raw);
    if (err != ESP_OK) return;

    message_envelope_t *msg = msg_pool_alloc(0);
    if (!msg) return;

    /* Format as JSON payload */
    int len = snprintf((char *)msg->payload, MSG_PAYLOAD_MAX,
                       "{\"%s\":%d}", c->field_name, raw);
    if (len > 0) msg->payload_len = (uint16_t)len;

    strncpy(msg->source_id, "gpio_adc", sizeof(msg->source_id) - 1);
    strncpy(msg->device_id, c->device_id, sizeof(msg->device_id) - 1);
    msg->device_flags = DEV_FLAG_AUTHENTICATED | DEV_FLAG_KNOWN_DEVICE;
    snprintf(msg->topic, sizeof(msg->topic), "adc/%s", c->device_id);

    if (xQueueSend(c->out_queue, &msg, 0) != pdTRUE) {
        msg_pool_free(msg);
    }
}

static esp_err_t gpio_adc_init(const cJSON *config, void **ctx)
{
    gpio_adc_ctx_t *c = calloc(1, sizeof(gpio_adc_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *j;
    j = cJSON_GetObjectItem(config, "channel");
    c->adc_channel = cJSON_IsNumber(j) ? j->valueint : 0;

    j = cJSON_GetObjectItem(config, "unit");
    c->adc_unit = cJSON_IsNumber(j) ? j->valueint : 0;

    j = cJSON_GetObjectItem(config, "sample_ms");
    c->sample_ms = cJSON_IsNumber(j) ? (uint32_t)j->valueint : 1000;

    j = cJSON_GetObjectItem(config, "device_id");
    strncpy(c->device_id, cJSON_IsString(j) ? j->valuestring : "adc_local",
            sizeof(c->device_id) - 1);

    j = cJSON_GetObjectItem(config, "field");
    strncpy(c->field_name, cJSON_IsString(j) ? j->valuestring : "raw",
            sizeof(c->field_name) - 1);

    ESP_LOGI(TAG, "gpio_adc: unit=%d ch=%d sample=%lums device=%s",
             c->adc_unit, c->adc_channel, (unsigned long)c->sample_ms, c->device_id);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t gpio_adc_start(void *ctx, QueueHandle_t out_queue)
{
    gpio_adc_ctx_t *c = (gpio_adc_ctx_t *)ctx;
    c->out_queue = out_queue;

    adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id = c->adc_unit,
    };
    esp_err_t err = adc_oneshot_new_unit(&unit_cfg, &c->adc_handle);
    if (err != ESP_OK) return err;

    adc_oneshot_chan_cfg_t chan_cfg = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    err = adc_oneshot_config_channel(c->adc_handle, c->adc_channel, &chan_cfg);
    if (err != ESP_OK) return err;

    c->timer = xTimerCreate("gpio_adc", pdMS_TO_TICKS(c->sample_ms),
                             pdTRUE, c, sample_timer_cb);
    if (!c->timer) return ESP_FAIL;

    xTimerStart(c->timer, 0);
    return ESP_OK;
}

static void gpio_adc_stop(void *ctx)
{
    gpio_adc_ctx_t *c = (gpio_adc_ctx_t *)ctx;
    if (c) {
        if (c->timer) xTimerDelete(c->timer, portMAX_DELAY);
        if (c->adc_handle) adc_oneshot_del_unit(c->adc_handle);
        free(c);
    }
}

const module_descriptor_t gpio_adc_descriptor = {
    .name  = "gpio_adc",
    .type  = MODULE_INGRESS,
    .init  = gpio_adc_init,
    .start = gpio_adc_start,
    .stop  = gpio_adc_stop,
};

