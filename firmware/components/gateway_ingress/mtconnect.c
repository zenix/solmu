/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * mtconnect.c — MTConnect ingress plugin.
 *
 * Polls an MTConnect Agent over HTTP REST and extracts data items
 * from the XML response using a SAX parser. Supports /current and
 * /sample modes with automatic sequence tracking.
 *
 * Uses a dedicated FreeRTOS task instead of a timer to avoid blocking
 * the timer daemon during HTTP + XML parse cycles.
 */

#include "module_registry.h"
#include "message.h"
#include "mtc_xml_parser.h"
#include "esp_log.h"
#include "esp_http_client.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "mtconnect";

#define MTC_READ_BUF_SIZE  2048
#define MTC_TASK_STACK     6144
#define MTC_URL_BUF_SIZE   384

typedef struct {
    char              base_url[256];
    uint32_t          interval_ms;
    char              device_id[32];
    int               mode;           /* 0=current, 1=sample */
    uint32_t          sample_count;
    char              auth_header[128];
    char              username[64];
    char              password[64];
    char              ca_cert_pem[2048];
    char              data_items[MTC_MAX_DATA_ITEMS][MTC_DATA_ITEM_NAME_LEN];
    int               data_item_count;
    QueueHandle_t     out_queue;
    TaskHandle_t      task;
    volatile bool     running;
    int64_t           next_sequence;
    mtc_parse_state_t *parser;
    char              *read_buf;
} mtconnect_ctx_t;

/* Callback context passed through the parser */
typedef struct {
    mtconnect_ctx_t *ctx;
} mtc_cb_ctx_t;

static void item_callback(const mtc_data_item_t *item, void *user_data)
{
    mtc_cb_ctx_t *cb_ctx = (mtc_cb_ctx_t *)user_data;
    mtconnect_ctx_t *c = cb_ctx->ctx;

    message_envelope_t *msg = msg_pool_alloc(0);
    if (!msg) return;

    snprintf(msg->topic, sizeof(msg->topic), "mtconnect/%s/%s",
             c->device_id, item->elem_name);
    strncpy(msg->source_id, "mtconnect", sizeof(msg->source_id) - 1);
    strncpy(msg->device_id, c->device_id, sizeof(msg->device_id) - 1);
    msg->device_flags = DEV_FLAG_KNOWN_DEVICE;

    int n = snprintf((char *)msg->payload, MSG_PAYLOAD_MAX,
                     "{\"id\":\"%s\",\"n\":\"%s\",\"v\":\"%s\","
                     "\"ts\":\"%s\",\"c\":\"%s\",\"cat\":\"%s\"}",
                     item->data_item_id ? item->data_item_id : "",
                     item->elem_name ? item->elem_name : "",
                     item->value ? item->value : "",
                     item->timestamp ? item->timestamp : "",
                     item->component ? item->component : "",
                     item->category ? item->category : "");
    if (n > 0) {
        msg->payload_len = (uint16_t)(n < MSG_PAYLOAD_MAX ? n : MSG_PAYLOAD_MAX - 1);
    }

    if (xQueueSend(c->out_queue, &msg, pdMS_TO_TICKS(100)) != pdTRUE) {
        msg_pool_free(msg);
    }
}

static void do_poll(mtconnect_ctx_t *c, mtc_cb_ctx_t *cb_ctx)
{
    char url_buf[MTC_URL_BUF_SIZE];

    /* Build URL */
    if (c->mode == 1 && c->next_sequence >= 0) {
        /* Sample mode with known sequence */
        snprintf(url_buf, sizeof(url_buf), "%s/sample?from=%lld&count=%lu",
                 c->base_url, (long long)c->next_sequence,
                 (unsigned long)c->sample_count);
    } else {
        /* Current mode, or sample mode bootstrapping */
        snprintf(url_buf, sizeof(url_buf), "%s/current", c->base_url);
    }

    esp_http_client_config_t cfg = {
        .url = url_buf,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 10000,
        .username = c->username[0] ? c->username : NULL,
        .password = c->password[0] ? c->password : NULL,
        .auth_type = c->username[0] ? HTTP_AUTH_TYPE_BASIC : HTTP_AUTH_TYPE_NONE,
        .cert_pem = c->ca_cert_pem[0] ? c->ca_cert_pem : NULL,
    };

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return;

    if (c->auth_header[0]) {
        esp_http_client_set_header(client, "Authorization", c->auth_header);
    }

    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "HTTP open failed: %s", esp_err_to_name(err));
        esp_http_client_cleanup(client);
        return;
    }

    int content_len = esp_http_client_fetch_headers(client);
    (void)content_len;

    int status = esp_http_client_get_status_code(client);
    if (status < 200 || status >= 300) {
        ESP_LOGW(TAG, "HTTP %d from %s — skipping parse", status, c->base_url);
        esp_http_client_cleanup(client);
        return;
    }

    /* Reset parser for this response */
    mtc_parser_reset(c->parser);

    /* Stream-read and parse */
    int read_len;
    while ((read_len = esp_http_client_read(client, c->read_buf, MTC_READ_BUF_SIZE)) > 0) {
        mtc_parser_feed(c->parser, c->read_buf, (size_t)read_len);
    }

    /* Update sequence for next poll */
    int64_t seq = mtc_parser_get_next_sequence(c->parser);
    if (seq >= 0) {
        c->next_sequence = seq;
    }

    esp_http_client_cleanup(client);
}

static void mtconnect_poll_task(void *arg)
{
    mtconnect_ctx_t *c = (mtconnect_ctx_t *)arg;
    mtc_cb_ctx_t cb_ctx = { .ctx = c };

    /* Recreate parser with callback pointing to our stack cb_ctx */
    if (c->parser) {
        mtc_parser_destroy(c->parser);
    }
    /* Use device_id as the DeviceStream name filter — in the config-ui
     * workflow the device pool entry is named after the MTConnect device. */
    c->parser = mtc_parser_create(c->device_id,
                                   c->data_items, c->data_item_count,
                                   item_callback, &cb_ctx);
    if (!c->parser) {
        ESP_LOGE(TAG, "Failed to create parser");
        c->running = false;
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "Poll task started: %s mode=%s interval=%lums",
             c->base_url, c->mode ? "sample" : "current",
             (unsigned long)c->interval_ms);

    while (c->running) {
        do_poll(c, &cb_ctx);
        vTaskDelay(pdMS_TO_TICKS(c->interval_ms));
    }

    ESP_LOGI(TAG, "Poll task exiting");
    vTaskDelete(NULL);
}

/**
 * Resolve device_id and auth credentials from the auth map injected by
 * config-ui assembly.  The auth map looks like:
 *   "auth": { "<device_id>": { "method":"userpass", "username":"...", "password":"..." } }
 * The first key is the device_id; its value contains the credentials.
 * Falls back to legacy top-level device_id / username / password fields.
 */
static void resolve_auth_map(mtconnect_ctx_t *c, const cJSON *config)
{
    const cJSON *auth = cJSON_GetObjectItem(config, "auth");
    if (!cJSON_IsObject(auth)) return;

    /* Use the first entry in the auth map */
    const cJSON *entry = auth->child;
    if (!entry) return;

    /* Key is the device_id (from the devices pool) */
    if (entry->string && entry->string[0] && !c->device_id[0]) {
        strncpy(c->device_id, entry->string, sizeof(c->device_id) - 1);
    }

    if (!cJSON_IsObject(entry)) return;

    const cJSON *method = cJSON_GetObjectItem(entry, "method");
    const char *m = cJSON_IsString(method) ? method->valuestring : "";

    if (strcmp(m, "userpass") == 0) {
        const cJSON *u = cJSON_GetObjectItem(entry, "username");
        const cJSON *p = cJSON_GetObjectItem(entry, "password");
        if (cJSON_IsString(u) && !c->username[0])
            strncpy(c->username, u->valuestring, sizeof(c->username) - 1);
        if (cJSON_IsString(p) && !c->password[0])
            strncpy(c->password, p->valuestring, sizeof(c->password) - 1);
    } else if (strcmp(m, "token") == 0) {
        const cJSON *t = cJSON_GetObjectItem(entry, "token");
        if (cJSON_IsString(t) && !c->auth_header[0]) {
            snprintf(c->auth_header, sizeof(c->auth_header), "Bearer %s", t->valuestring);
        }
    }
}

static esp_err_t mtconnect_init(const cJSON *config, void **ctx)
{
    mtconnect_ctx_t *c = calloc(1, sizeof(mtconnect_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    c->read_buf = malloc(MTC_READ_BUF_SIZE);
    if (!c->read_buf) {
        free(c);
        return ESP_ERR_NO_MEM;
    }

    const cJSON *j;

    j = cJSON_GetObjectItem(config, "base_url");
    if (cJSON_IsString(j)) strncpy(c->base_url, j->valuestring, sizeof(c->base_url) - 1);

    j = cJSON_GetObjectItem(config, "interval_ms");
    c->interval_ms = cJSON_IsNumber(j) ? (uint32_t)j->valueint : 5000;

    /* Legacy: direct device_id in config (backward compat) */
    j = cJSON_GetObjectItem(config, "device_id");
    if (cJSON_IsString(j)) strncpy(c->device_id, j->valuestring, sizeof(c->device_id) - 1);

    j = cJSON_GetObjectItem(config, "mode");
    if (cJSON_IsString(j)) {
        c->mode = (strcmp(j->valuestring, "sample") == 0) ? 1 : 0;
    }

    j = cJSON_GetObjectItem(config, "sample_count");
    c->sample_count = cJSON_IsNumber(j) ? (uint32_t)j->valueint : 100;

    /* Legacy: direct auth fields (backward compat) */
    j = cJSON_GetObjectItem(config, "auth_header");
    if (cJSON_IsString(j)) strncpy(c->auth_header, j->valuestring, sizeof(c->auth_header) - 1);

    j = cJSON_GetObjectItem(config, "username");
    if (cJSON_IsString(j)) strncpy(c->username, j->valuestring, sizeof(c->username) - 1);

    j = cJSON_GetObjectItem(config, "password");
    if (cJSON_IsString(j)) strncpy(c->password, j->valuestring, sizeof(c->password) - 1);

    j = cJSON_GetObjectItem(config, "ca_cert_pem");
    if (cJSON_IsString(j)) strncpy(c->ca_cert_pem, j->valuestring, sizeof(c->ca_cert_pem) - 1);

    /* Parse data_items array */
    j = cJSON_GetObjectItem(config, "data_items");
    if (cJSON_IsArray(j)) {
        int count = cJSON_GetArraySize(j);
        if (count > MTC_MAX_DATA_ITEMS) count = MTC_MAX_DATA_ITEMS;
        c->data_item_count = count;
        for (int i = 0; i < count; i++) {
            const cJSON *item = cJSON_GetArrayItem(j, i);
            if (cJSON_IsString(item)) {
                strncpy(c->data_items[i], item->valuestring, MTC_DATA_ITEM_NAME_LEN - 1);
            }
        }
    }

    /* Resolve device_id + credentials from auth map (config-ui assembly) */
    resolve_auth_map(c, config);

    c->next_sequence = -1;

    ESP_LOGI(TAG, "init: base_url=%s device_id=%s mode=%s interval=%lums data_items=%d",
             c->base_url, c->device_id,
             c->mode ? "sample" : "current",
             (unsigned long)c->interval_ms, c->data_item_count);

    *ctx = c;
    return ESP_OK;
}

static esp_err_t mtconnect_start(void *ctx, QueueHandle_t out_queue)
{
    mtconnect_ctx_t *c = (mtconnect_ctx_t *)ctx;
    c->out_queue = out_queue;
    c->running = true;

    BaseType_t ret = xTaskCreate(mtconnect_poll_task, "mtconnect",
                                  MTC_TASK_STACK, c, 5, &c->task);
    if (ret != pdPASS) {
        ESP_LOGE(TAG, "Failed to create poll task");
        c->running = false;
        return ESP_FAIL;
    }

    return ESP_OK;
}

static void mtconnect_stop(void *ctx)
{
    mtconnect_ctx_t *c = (mtconnect_ctx_t *)ctx;
    if (!c) return;

    c->running = false;

    /* Wait for task to exit */
    if (c->task) {
        /* Give task time to notice running=false and exit */
        vTaskDelay(pdMS_TO_TICKS(200));
        c->task = NULL;
    }

    if (c->parser) {
        mtc_parser_destroy(c->parser);
        c->parser = NULL;
    }

    free(c->read_buf);
    memset(c, 0, sizeof(mtconnect_ctx_t));
    free(c);
}

const module_descriptor_t mtconnect_descriptor = {
    .name  = "mtconnect",
    .type  = MODULE_INGRESS,
    .init  = mtconnect_init,
    .start = mtconnect_start,
    .stop  = mtconnect_stop,
};
