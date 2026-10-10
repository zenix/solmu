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
#include <string.h>
#include <stdio.h>

static const char *TAG = "http_send";

typedef struct {
    char                       url[256];
    esp_http_client_method_t   method;
    char                       content_type[64];
    char                       auth_header[128];
    char                       username[64];
    char                       password[64];
    char                       ca_cert_pem[2048];
    char                       client_cert_pem[2048];
    char                       client_key_pem[2048];
} http_send_ctx_t;

/* Replace {device_id} placeholder in URL template */
static void expand_url(const char *tmpl, const char *device_id,
                       char *out, size_t out_len)
{
    const char *p = strstr(tmpl, "{device_id}");
    if (p && device_id[0]) {
        size_t prefix_len = (size_t)(p - tmpl);
        if (prefix_len >= out_len) { strncpy(out, tmpl, out_len - 1); out[out_len - 1] = '\0'; return; }
        memcpy(out, tmpl, prefix_len);
        size_t dev_len = strlen(device_id);
        if (prefix_len + dev_len >= out_len) { strncpy(out, tmpl, out_len - 1); out[out_len - 1] = '\0'; return; }
        memcpy(out + prefix_len, device_id, dev_len);
        const char *suffix = p + 11; /* strlen("{device_id}") */
        strncpy(out + prefix_len + dev_len, suffix, out_len - prefix_len - dev_len - 1);
    } else {
        strncpy(out, tmpl, out_len - 1);
    }
    out[out_len - 1] = '\0';
}

static esp_http_client_method_t parse_method(const char *m)
{
    if (!m) return HTTP_METHOD_POST;
    if (strcasecmp(m, "PUT") == 0)   return HTTP_METHOD_PUT;
    if (strcasecmp(m, "PATCH") == 0) return HTTP_METHOD_PATCH;
    return HTTP_METHOD_POST;
}

static esp_err_t http_send_init(const cJSON *config, void **ctx)
{
    http_send_ctx_t *c = calloc(1, sizeof(http_send_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *j;

    j = cJSON_GetObjectItem(config, "url");
    if (cJSON_IsString(j)) {
        strncpy(c->url, j->valuestring, sizeof(c->url) - 1);
    }

    j = cJSON_GetObjectItem(config, "method");
    c->method = parse_method(cJSON_IsString(j) ? j->valuestring : NULL);

    j = cJSON_GetObjectItem(config, "content_type");
    if (cJSON_IsString(j)) {
        strncpy(c->content_type, j->valuestring, sizeof(c->content_type) - 1);
    } else {
        strncpy(c->content_type, "application/json", sizeof(c->content_type) - 1);
    }

    j = cJSON_GetObjectItem(config, "auth_header");
    if (cJSON_IsString(j)) {
        strncpy(c->auth_header, j->valuestring, sizeof(c->auth_header) - 1);
    }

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

    ESP_LOGI(TAG, "http_send: url='%s' content_type='%s'", c->url, c->content_type);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t http_send_send(void *ctx, const message_envelope_t *msg)
{
    http_send_ctx_t *c = (http_send_ctx_t *)ctx;

    char expanded_url[256];
    expand_url(c->url, msg->device_id, expanded_url, sizeof(expanded_url));

    esp_http_client_config_t http_cfg = {
        .url = expanded_url,
        .method = c->method,
        .timeout_ms = 10000,
        .username = c->username[0] ? c->username : NULL,
        .password = c->password[0] ? c->password : NULL,
        .auth_type = c->username[0] ? HTTP_AUTH_TYPE_BASIC : HTTP_AUTH_TYPE_NONE,
        .cert_pem = c->ca_cert_pem[0] ? c->ca_cert_pem : NULL,
        .client_cert_pem = c->client_cert_pem[0] ? c->client_cert_pem : NULL,
        .client_key_pem = c->client_key_pem[0] ? c->client_key_pem : NULL,
    };

    esp_http_client_handle_t client = esp_http_client_init(&http_cfg);
    if (!client) {
        ESP_LOGE(TAG, "Failed to init HTTP client");
        return ESP_FAIL;
    }

    esp_http_client_set_header(client, "Content-Type", c->content_type);
    /* Explicit auth_header takes priority over username/password */
    if (c->auth_header[0]) {
        esp_http_client_set_header(client, "Authorization", c->auth_header);
    }
    esp_http_client_set_post_field(client, (const char *)msg->payload, msg->payload_len);

    esp_err_t err = esp_http_client_perform(client);
    if (err == ESP_OK) {
        int status = esp_http_client_get_status_code(client);
        int content_len = esp_http_client_get_content_length(client);
        ESP_LOGD(TAG, "%s %s → %d (%d bytes)", c->method == HTTP_METHOD_PUT ? "PUT" : "POST",
                 expanded_url, status, content_len);

        if (status < 200 || status >= 300) {
            ESP_LOGW(TAG, "HTTP error %d for %s", status, expanded_url);
            err = ESP_FAIL;
        }
    } else {
        ESP_LOGE(TAG, "HTTP request failed: %s", esp_err_to_name(err));
    }

    esp_http_client_cleanup(client);
    return err;
}

static void http_send_stop(void *ctx)
{
    if (ctx) {
        memset(ctx, 0, sizeof(http_send_ctx_t));
        free(ctx);
    }
}

const module_descriptor_t http_send_descriptor = {
    .name = "http_send",
    .type = MODULE_EGRESS,
    .init = http_send_init,
    .send = http_send_send,
    .stop = http_send_stop,
};

/* Backward-compatible alias so configs with "type":"https_post" still work */
const module_descriptor_t https_post_descriptor = {
    .name = "https_post",
    .type = MODULE_EGRESS,
    .init = http_send_init,
    .send = http_send_send,
    .stop = http_send_stop,
};
