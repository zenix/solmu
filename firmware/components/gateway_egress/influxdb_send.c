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
#include "freertos/semphr.h"
#include <string.h>
#include <stdio.h>
#include <inttypes.h>

static const char *TAG = "influxdb_send";

#define INFLUXDB_MAX_TAG_FIELDS  4
#define INFLUXDB_DEFAULT_BATCH_COUNT 10
#define INFLUXDB_DEFAULT_BATCH_MS    5000
#define INFLUXDB_DEFAULT_BUF_CAP     4096

typedef struct {
    /* Connection config */
    char     url[256];
    char     auth_header[128];
    char     username[64];
    char     password[64];
    char     ca_cert_pem[2048];
    /* Line protocol config */
    char     measurement[32];
    char     tag_fields[INFLUXDB_MAX_TAG_FIELDS][32];
    int      tag_field_count;
    /* Batching config */
    int      batch_count;
    int      batch_ms;
    /* Runtime state */
    char            *batch_buf;
    int              batch_buf_len;
    int              batch_buf_cap;
    int              batch_msg_count;
    TimerHandle_t    flush_timer;
    SemaphoreHandle_t mutex;
} influxdb_ctx_t;

/* Forward declaration */
static void flush_batch(influxdb_ctx_t *c);

/* ------------------------------------------------------------------ */
/* Line protocol formatting                                            */
/* ------------------------------------------------------------------ */

/* Escape tag key/value: commas, equals, spaces */
static int escape_tag(char *dst, size_t dst_len, const char *src)
{
    size_t o = 0;
    for (const char *p = src; *p && o < dst_len - 1; p++) {
        if (*p == ',' || *p == '=' || *p == ' ') {
            if (o + 1 >= dst_len - 1) break;
            dst[o++] = '\\';
        }
        dst[o++] = *p;
    }
    dst[o] = '\0';
    return (int)o;
}

/* Format a single message as InfluxDB line protocol and append to buffer.
 * Returns ESP_OK on success, ESP_ERR_NO_MEM if buffer is full. */
static esp_err_t format_line(influxdb_ctx_t *c, const message_envelope_t *msg)
{
    char buf[MSG_PAYLOAD_MAX + 1];
    size_t len = msg->payload_len < MSG_PAYLOAD_MAX ? msg->payload_len : MSG_PAYLOAD_MAX;
    memcpy(buf, msg->payload, len);
    buf[len] = '\0';

    cJSON *json = cJSON_Parse(buf);
    if (!json) {
        ESP_LOGW(TAG, "Failed to parse payload as JSON");
        return ESP_ERR_INVALID_ARG;
    }

    /* Start building line in a local buffer */
    char line[512];
    int pos = 0;
    int remaining;

    /* Measurement name */
    char esc[64];
    escape_tag(esc, sizeof(esc), c->measurement);
    pos += snprintf(line + pos, sizeof(line) - pos, "%s", esc);

    /* device_id tag (always present) */
    if (msg->device_id[0]) {
        escape_tag(esc, sizeof(esc), msg->device_id);
        pos += snprintf(line + pos, sizeof(line) - pos, ",device_id=%s", esc);
    }

    /* Configured tag fields — extract from JSON and add as tags */
    for (int i = 0; i < c->tag_field_count; i++) {
        cJSON *tag_val = cJSON_GetObjectItem(json, c->tag_fields[i]);
        if (!tag_val) continue;

        char val_str[64];
        if (cJSON_IsString(tag_val)) {
            escape_tag(val_str, sizeof(val_str), tag_val->valuestring);
        } else if (cJSON_IsNumber(tag_val)) {
            snprintf(val_str, sizeof(val_str), "%g", tag_val->valuedouble);
        } else {
            continue;
        }

        escape_tag(esc, sizeof(esc), c->tag_fields[i]);
        pos += snprintf(line + pos, sizeof(line) - pos, ",%s=%s", esc, val_str);

        /* Remove tag field from JSON so it doesn't appear as a field too */
        cJSON_DeleteItemFromObject(json, c->tag_fields[i]);
    }

    /* Space separator before fields */
    if (pos < (int)sizeof(line) - 1) {
        line[pos++] = ' ';
        line[pos] = '\0';
    }

    /* Iterate remaining JSON fields as line protocol fields */
    int field_count = 0;
    cJSON *item = NULL;
    cJSON_ArrayForEach(item, json) {
        if (!item->string) continue;

        if (field_count > 0 && pos < (int)sizeof(line) - 1) {
            line[pos++] = ',';
            line[pos] = '\0';
        }

        escape_tag(esc, sizeof(esc), item->string);

        if (cJSON_IsNumber(item)) {
            pos += snprintf(line + pos, sizeof(line) - pos, "%s=%g", esc, item->valuedouble);
            field_count++;
        } else if (cJSON_IsString(item)) {
            /* String fields are quoted in line protocol */
            pos += snprintf(line + pos, sizeof(line) - pos, "%s=\"%s\"",
                            esc, item->valuestring);
            field_count++;
        } else if (cJSON_IsBool(item)) {
            pos += snprintf(line + pos, sizeof(line) - pos, "%s=%s",
                            esc, cJSON_IsTrue(item) ? "true" : "false");
            field_count++;
        }

        if (pos >= (int)sizeof(line) - 1) break;
    }

    cJSON_Delete(json);

    if (field_count == 0) {
        ESP_LOGW(TAG, "No fields in payload, skipping");
        return ESP_ERR_INVALID_ARG;
    }

    /* Timestamp handling.
     * The message pool sets timestamp_ms from xTaskGetTickCount() (system
     * uptime), not epoch time.  ESP32 has no RTC so these values are small
     * relative numbers (seconds since boot), not wall-clock milliseconds.
     * Sending a small uptime value as nanoseconds would place the point in
     * 1970, which is almost certainly wrong.  We use a simple heuristic:
     * if timestamp_ms < 2020-01-01 in ms (~1577836800000) it is not epoch
     * time, so we omit the timestamp and let InfluxDB assign server time. */
    uint32_t ts_ms = msg->timestamp_ms;
    /* uint32_t max is ~4.29 billion ms ≈ 1970 + 49 days, so any uint32
     * value from xTaskGetTickCount is always < epoch 2020.  Omit always
     * unless the caller explicitly set a real epoch timestamp (which would
     * require a 64-bit field — future enhancement). */
    (void)ts_ms;
    pos += snprintf(line + pos, sizeof(line) - pos, "\n");

    /* Append to batch buffer */
    remaining = c->batch_buf_cap - c->batch_buf_len;
    if (pos > remaining) {
        ESP_LOGW(TAG, "Batch buffer full, flushing early");
        flush_batch(c);
        remaining = c->batch_buf_cap - c->batch_buf_len;
        if (pos > remaining) {
            ESP_LOGE(TAG, "Single line exceeds buffer capacity");
            return ESP_ERR_NO_MEM;
        }
    }

    memcpy(c->batch_buf + c->batch_buf_len, line, pos);
    c->batch_buf_len += pos;
    c->batch_msg_count++;

    return ESP_OK;
}

/* ------------------------------------------------------------------ */
/* HTTP flush                                                          */
/* ------------------------------------------------------------------ */

static void flush_batch(influxdb_ctx_t *c)
{
    if (c->batch_buf_len == 0) return;

    esp_http_client_config_t http_cfg = {
        .url = c->url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 10000,
        .username = c->username[0] ? c->username : NULL,
        .password = c->password[0] ? c->password : NULL,
        .auth_type = c->username[0] ? HTTP_AUTH_TYPE_BASIC : HTTP_AUTH_TYPE_NONE,
        .cert_pem = c->ca_cert_pem[0] ? c->ca_cert_pem : NULL,
    };

    esp_http_client_handle_t client = esp_http_client_init(&http_cfg);
    if (!client) {
        ESP_LOGE(TAG, "Failed to init HTTP client");
        goto reset;
    }

    esp_http_client_set_header(client, "Content-Type", "text/plain; charset=utf-8");
    if (c->auth_header[0]) {
        esp_http_client_set_header(client, "Authorization", c->auth_header);
    }
    esp_http_client_set_post_field(client, c->batch_buf, c->batch_buf_len);

    esp_err_t err = esp_http_client_perform(client);
    if (err == ESP_OK) {
        int status = esp_http_client_get_status_code(client);
        ESP_LOGI(TAG, "Flushed %d lines (%d bytes) → HTTP %d",
                 c->batch_msg_count, c->batch_buf_len, status);
        if (status < 200 || status >= 300) {
            ESP_LOGW(TAG, "InfluxDB write error HTTP %d", status);
        }
    } else {
        ESP_LOGE(TAG, "HTTP request failed: %s", esp_err_to_name(err));
    }

    esp_http_client_cleanup(client);

reset:
    c->batch_buf_len = 0;
    c->batch_msg_count = 0;
}

/* ------------------------------------------------------------------ */
/* Timer callback                                                      */
/* ------------------------------------------------------------------ */

static void timer_callback(TimerHandle_t timer)
{
    influxdb_ctx_t *c = (influxdb_ctx_t *)pvTimerGetTimerID(timer);
    if (xSemaphoreTake(c->mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        flush_batch(c);
        xSemaphoreGive(c->mutex);
    }
}

/* ------------------------------------------------------------------ */
/* Module interface                                                    */
/* ------------------------------------------------------------------ */

static esp_err_t influxdb_init(const cJSON *config, void **ctx)
{
    influxdb_ctx_t *c = calloc(1, sizeof(influxdb_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *j;

    j = cJSON_GetObjectItem(config, "url");
    if (!cJSON_IsString(j) || j->valuestring[0] == '\0') {
        ESP_LOGE(TAG, "'url' is required");
        free(c);
        return ESP_ERR_INVALID_ARG;
    }
    strncpy(c->url, j->valuestring, sizeof(c->url) - 1);

    j = cJSON_GetObjectItem(config, "token");
    if (cJSON_IsString(j)) {
        snprintf(c->auth_header, sizeof(c->auth_header), "Token %s", j->valuestring);
    }

    j = cJSON_GetObjectItem(config, "username");
    if (cJSON_IsString(j)) strncpy(c->username, j->valuestring, sizeof(c->username) - 1);

    j = cJSON_GetObjectItem(config, "password");
    if (cJSON_IsString(j)) strncpy(c->password, j->valuestring, sizeof(c->password) - 1);

    j = cJSON_GetObjectItem(config, "ca_cert_pem");
    if (cJSON_IsString(j)) strncpy(c->ca_cert_pem, j->valuestring, sizeof(c->ca_cert_pem) - 1);

    j = cJSON_GetObjectItem(config, "measurement");
    if (cJSON_IsString(j)) {
        strncpy(c->measurement, j->valuestring, sizeof(c->measurement) - 1);
    } else {
        strncpy(c->measurement, "sensor", sizeof(c->measurement) - 1);
    }

    j = cJSON_GetObjectItem(config, "tag_fields");
    if (cJSON_IsArray(j)) {
        int count = cJSON_GetArraySize(j);
        if (count > INFLUXDB_MAX_TAG_FIELDS) count = INFLUXDB_MAX_TAG_FIELDS;
        c->tag_field_count = count;
        for (int i = 0; i < count; i++) {
            cJSON *elem = cJSON_GetArrayItem(j, i);
            if (cJSON_IsString(elem)) {
                strncpy(c->tag_fields[i], elem->valuestring, sizeof(c->tag_fields[i]) - 1);
            }
        }
    }

    j = cJSON_GetObjectItem(config, "batch_count");
    c->batch_count = cJSON_IsNumber(j) ? j->valueint : INFLUXDB_DEFAULT_BATCH_COUNT;
    if (c->batch_count < 1) c->batch_count = 1;

    j = cJSON_GetObjectItem(config, "batch_ms");
    c->batch_ms = cJSON_IsNumber(j) ? j->valueint : INFLUXDB_DEFAULT_BATCH_MS;
    if (c->batch_ms < 100) c->batch_ms = 100;

    j = cJSON_GetObjectItem(config, "batch_buf_size");
    c->batch_buf_cap = cJSON_IsNumber(j) ? j->valueint : INFLUXDB_DEFAULT_BUF_CAP;
    if (c->batch_buf_cap < 512) c->batch_buf_cap = 512;

    c->batch_buf = calloc(1, c->batch_buf_cap);
    if (!c->batch_buf) {
        free(c);
        return ESP_ERR_NO_MEM;
    }

    c->mutex = xSemaphoreCreateMutex();
    if (!c->mutex) {
        free(c->batch_buf);
        free(c);
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "influxdb_send: url='%s' measurement='%s' batch=%d/%dms",
             c->url, c->measurement, c->batch_count, c->batch_ms);

    *ctx = c;
    return ESP_OK;
}

static esp_err_t influxdb_start(void *ctx, QueueHandle_t out_queue)
{
    (void)out_queue;
    influxdb_ctx_t *c = (influxdb_ctx_t *)ctx;

    c->flush_timer = xTimerCreate("influxdb_flush",
                                  pdMS_TO_TICKS(c->batch_ms),
                                  pdTRUE,   /* auto-reload */
                                  c,        /* timer ID = context pointer */
                                  timer_callback);
    if (!c->flush_timer) {
        ESP_LOGE(TAG, "Failed to create flush timer");
        return ESP_FAIL;
    }
    xTimerStart(c->flush_timer, portMAX_DELAY);

    return ESP_OK;
}

static esp_err_t influxdb_send(void *ctx, const message_envelope_t *msg)
{
    influxdb_ctx_t *c = (influxdb_ctx_t *)ctx;

    if (xSemaphoreTake(c->mutex, pdMS_TO_TICKS(1000)) != pdTRUE) {
        ESP_LOGW(TAG, "Failed to acquire mutex");
        return ESP_ERR_TIMEOUT;
    }

    esp_err_t err = format_line(c, msg);

    /* Flush if batch count reached */
    if (err == ESP_OK && c->batch_msg_count >= c->batch_count) {
        flush_batch(c);
        /* Reset timer since we just flushed */
        if (c->flush_timer) {
            xTimerReset(c->flush_timer, 0);
        }
    }

    xSemaphoreGive(c->mutex);
    return err;
}

static void influxdb_stop(void *ctx)
{
    if (!ctx) return;
    influxdb_ctx_t *c = (influxdb_ctx_t *)ctx;

    /* Stop and delete timer */
    if (c->flush_timer) {
        xTimerStop(c->flush_timer, portMAX_DELAY);
        xTimerDelete(c->flush_timer, portMAX_DELAY);
        c->flush_timer = NULL;
    }

    /* Flush remaining data */
    if (c->mutex) {
        xSemaphoreTake(c->mutex, portMAX_DELAY);
        flush_batch(c);
        xSemaphoreGive(c->mutex);
        vSemaphoreDelete(c->mutex);
        c->mutex = NULL;
    }

    /* Zero credentials before freeing */
    if (c->batch_buf) {
        free(c->batch_buf);
        c->batch_buf = NULL;
    }
    memset(c, 0, sizeof(influxdb_ctx_t));
    free(c);
}

const module_descriptor_t influxdb_send_descriptor = {
    .name  = "influxdb_send",
    .type  = MODULE_EGRESS,
    .init  = influxdb_init,
    .start = influxdb_start,
    .send  = influxdb_send,
    .stop  = influxdb_stop,
};
