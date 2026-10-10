/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "module_registry.h"
#include "message.h"
#include "ingress_auth.h"
#include "dead_letter.h"
#include "http_auth_helper.h"
#include "esp_log.h"
#include "esp_http_server.h"
#include "cJSON.h"
#include <string.h>

static const char *TAG = "http_listen";

typedef struct {
    httpd_handle_t server;
    QueueHandle_t  out_queue;
    uint16_t       port;
    char           uri[64];
    ingress_auth_store_t auth_store;
} http_listen_ctx_t;

static esp_err_t post_handler(httpd_req_t *req)
{
    http_listen_ctx_t *c = (http_listen_ctx_t *)req->user_ctx;

    message_envelope_t *msg = msg_pool_alloc(1);
    if (!msg) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Pool exhausted");
        return ESP_FAIL;
    }

    int recv_len = httpd_req_recv(req, (char *)msg->payload, MSG_PAYLOAD_MAX);
    if (recv_len <= 0) {
        msg_pool_free(msg);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "No data");
        return ESP_FAIL;
    }
    msg->payload_len = (uint16_t)recv_len;
    strncpy(msg->source_id, "http_listen", sizeof(msg->source_id) - 1);
    snprintf(msg->topic, sizeof(msg->topic), "http%.*s",
             (int)(sizeof(msg->topic) - 5), req->uri);

    /* Device authentication via Authorization header, X-Device-Id/Token, or Basic */
    if (c->auth_store.enabled) {
        http_auth_result_t auth = {0};
        esp_err_t auth_err = http_auth_authenticate(req, &c->auth_store, &auth);

        if (auth_err == ESP_OK) {
            strncpy(msg->device_id, auth.device_id, sizeof(msg->device_id) - 1);
            msg->device_flags = auth.device_flags;
        } else {
            dlq_push(msg, DLQ_REASON_AUTH_FAILED, 0);
            msg_pool_free(msg);
            if (auth_err == ESP_ERR_NOT_FOUND) {
                httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Unknown device");
            } else {
                httpd_resp_set_status(req, "401 Unauthorized");
                httpd_resp_set_hdr(req, "WWW-Authenticate",
                                   "Bearer realm=\"iotgw\", Basic realm=\"iotgw\"");
                httpd_resp_sendstr(req, "Authentication required");
            }
            return ESP_FAIL;
        }
    }

    if (xQueueSend(c->out_queue, &msg, pdMS_TO_TICKS(100)) != pdTRUE) {
        msg_pool_free(msg);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Queue full");
        return ESP_FAIL;
    }

    httpd_resp_sendstr(req, "OK");
    return ESP_OK;
}

static esp_err_t http_listen_init(const cJSON *config, void **ctx)
{
    http_listen_ctx_t *c = calloc(1, sizeof(http_listen_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *j;
    j = cJSON_GetObjectItem(config, "port");
    c->port = cJSON_IsNumber(j) ? (uint16_t)j->valueint : 8080;

    j = cJSON_GetObjectItem(config, "uri");
    strncpy(c->uri, cJSON_IsString(j) ? j->valuestring : "/ingest",
            sizeof(c->uri) - 1);

    ingress_auth_load(&c->auth_store, cJSON_GetObjectItem(config, "auth"));

    ESP_LOGI(TAG, "http_listen: port=%u uri=%s auth=%d",
             c->port, c->uri, c->auth_store.enabled);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t http_listen_start(void *ctx, QueueHandle_t out_queue)
{
    http_listen_ctx_t *c = (http_listen_ctx_t *)ctx;
    c->out_queue = out_queue;

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = c->port;
    config.stack_size = 4096;

    esp_err_t err = httpd_start(&c->server, &config);
    if (err != ESP_OK) return err;

    httpd_uri_t uri = {
        .uri      = c->uri,
        .method   = HTTP_POST,
        .handler  = post_handler,
        .user_ctx = c,
    };

    return httpd_register_uri_handler(c->server, &uri);
}

static void http_listen_stop(void *ctx)
{
    http_listen_ctx_t *c = (http_listen_ctx_t *)ctx;
    if (c) {
        if (c->server) httpd_stop(c->server);
        free(c);
    }
}

const module_descriptor_t http_listen_descriptor = {
    .name  = "http_listen",
    .type  = MODULE_INGRESS,
    .init  = http_listen_init,
    .start = http_listen_start,
    .stop  = http_listen_stop,
};

