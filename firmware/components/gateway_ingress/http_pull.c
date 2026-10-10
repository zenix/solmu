/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "module_registry.h"
#include "message.h"
#include "esp_log.h"
#include "esp_http_client.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"
#include <string.h>

static const char *TAG = "http_pull";

typedef struct {
    char          url[256];
    uint32_t      interval_ms;
    char          device_id[32];
    char          auth_header[128];
    char          username[64];
    char          password[64];
    char          ca_cert_pem[2048];
    char          client_cert_pem[2048];
    char          client_key_pem[2048];
    QueueHandle_t out_queue;
    TimerHandle_t timer;
} http_pull_ctx_t;

static void poll_timer_cb(TimerHandle_t timer)
{
    http_pull_ctx_t *c = (http_pull_ctx_t *)pvTimerGetTimerID(timer);

    esp_http_client_config_t cfg = {
        .url = c->url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 5000,
        .username = c->username[0] ? c->username : NULL,
        .password = c->password[0] ? c->password : NULL,
        .auth_type = c->username[0] ? HTTP_AUTH_TYPE_BASIC : HTTP_AUTH_TYPE_NONE,
        .cert_pem = c->ca_cert_pem[0] ? c->ca_cert_pem : NULL,
        .client_cert_pem = c->client_cert_pem[0] ? c->client_cert_pem : NULL,
        .client_key_pem = c->client_key_pem[0] ? c->client_key_pem : NULL,
    };

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return;

    /* Explicit auth_header takes priority over username/password */
    if (c->auth_header[0]) {
        esp_http_client_set_header(client, "Authorization", c->auth_header);
    }

    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        esp_http_client_cleanup(client);
        return;
    }

    int content_len = esp_http_client_fetch_headers(client);
    if (content_len <= 0) content_len = MSG_PAYLOAD_MAX;

    message_envelope_t *msg = msg_pool_alloc(0);
    if (!msg) {
        esp_http_client_cleanup(client);
        return;
    }

    int read_len = esp_http_client_read(client,
                                        (char *)msg->payload,
                                        MSG_PAYLOAD_MAX);
    if (read_len > 0) {
        msg->payload_len = (uint16_t)read_len;
        strncpy(msg->source_id, "http_pull", sizeof(msg->source_id) - 1);
        strncpy(msg->device_id, c->device_id, sizeof(msg->device_id) - 1);
        msg->device_flags = DEV_FLAG_KNOWN_DEVICE;
        snprintf(msg->topic, sizeof(msg->topic), "pull/%s", c->device_id);

        if (xQueueSend(c->out_queue, &msg, pdMS_TO_TICKS(100)) != pdTRUE) {
            msg_pool_free(msg);
        }
    } else {
        msg_pool_free(msg);
    }

    esp_http_client_cleanup(client);
}

static esp_err_t http_pull_init(const cJSON *config, void **ctx)
{
    http_pull_ctx_t *c = calloc(1, sizeof(http_pull_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *j;
    j = cJSON_GetObjectItem(config, "url");
    if (cJSON_IsString(j)) strncpy(c->url, j->valuestring, sizeof(c->url) - 1);

    j = cJSON_GetObjectItem(config, "interval_ms");
    c->interval_ms = cJSON_IsNumber(j) ? (uint32_t)j->valueint : 10000;

    j = cJSON_GetObjectItem(config, "device_id");
    if (cJSON_IsString(j)) strncpy(c->device_id, j->valuestring, sizeof(c->device_id) - 1);

    j = cJSON_GetObjectItem(config, "auth_header");
    if (cJSON_IsString(j)) strncpy(c->auth_header, j->valuestring, sizeof(c->auth_header) - 1);

    j = cJSON_GetObjectItem(config, "username");
    if (cJSON_IsString(j)) strncpy(c->username, j->valuestring, sizeof(c->username) - 1);

    j = cJSON_GetObjectItem(config, "password");
    if (cJSON_IsString(j)) strncpy(c->password, j->valuestring, sizeof(c->password) - 1);

    j = cJSON_GetObjectItem(config, "ca_cert_pem");
    if (cJSON_IsString(j)) strncpy(c->ca_cert_pem, j->valuestring, sizeof(c->ca_cert_pem) - 1);

    j = cJSON_GetObjectItem(config, "client_cert_pem");
    if (cJSON_IsString(j)) strncpy(c->client_cert_pem, j->valuestring, sizeof(c->client_cert_pem) - 1);

    j = cJSON_GetObjectItem(config, "client_key_pem");
    if (cJSON_IsString(j)) strncpy(c->client_key_pem, j->valuestring, sizeof(c->client_key_pem) - 1);

    ESP_LOGI(TAG, "http_pull: url=%s interval=%lums", c->url, (unsigned long)c->interval_ms);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t http_pull_start(void *ctx, QueueHandle_t out_queue)
{
    http_pull_ctx_t *c = (http_pull_ctx_t *)ctx;
    c->out_queue = out_queue;

    c->timer = xTimerCreate("http_pull", pdMS_TO_TICKS(c->interval_ms),
                             pdTRUE, c, poll_timer_cb);
    if (!c->timer) return ESP_FAIL;

    xTimerStart(c->timer, 0);
    return ESP_OK;
}

static void http_pull_stop(void *ctx)
{
    http_pull_ctx_t *c = (http_pull_ctx_t *)ctx;
    if (c) {
        if (c->timer) xTimerDelete(c->timer, portMAX_DELAY);
        memset(c, 0, sizeof(http_pull_ctx_t));
        free(c);
    }
}

const module_descriptor_t http_pull_descriptor = {
    .name  = "http_pull",
    .type  = MODULE_INGRESS,
    .init  = http_pull_init,
    .start = http_pull_start,
    .stop  = http_pull_stop,
};

/* Backward-compatible alias so configs with "type":"https_pull" still work */
const module_descriptor_t https_pull_descriptor = {
    .name  = "https_pull",
    .type  = MODULE_INGRESS,
    .init  = http_pull_init,
    .start = http_pull_start,
    .stop  = http_pull_stop,
};
