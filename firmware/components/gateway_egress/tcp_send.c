/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "module_registry.h"
#include "message.h"
#include "esp_log.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "cJSON.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "tcp_send";

typedef struct {
    char     host[128];
    uint16_t port;
    int      sock;
    bool     connected;
} tcp_send_ctx_t;

static esp_err_t tcp_connect(tcp_send_ctx_t *c)
{
    struct addrinfo hints = {
        .ai_family = AF_INET,
        .ai_socktype = SOCK_STREAM,
    };
    struct addrinfo *result = NULL;

    char port_str[8];
    snprintf(port_str, sizeof(port_str), "%u", c->port);

    int err = getaddrinfo(c->host, port_str, &hints, &result);
    if (err != 0 || !result) {
        ESP_LOGE(TAG, "DNS lookup failed for %s:%u", c->host, c->port);
        return ESP_FAIL;
    }

    c->sock = socket(result->ai_family, result->ai_socktype, result->ai_protocol);
    if (c->sock < 0) {
        freeaddrinfo(result);
        return ESP_FAIL;
    }

    if (connect(c->sock, result->ai_addr, result->ai_addrlen) != 0) {
        ESP_LOGE(TAG, "TCP connect failed to %s:%u", c->host, c->port);
        close(c->sock);
        c->sock = -1;
        freeaddrinfo(result);
        return ESP_FAIL;
    }

    freeaddrinfo(result);
    c->connected = true;
    ESP_LOGI(TAG, "Connected to %s:%u", c->host, c->port);
    return ESP_OK;
}

static esp_err_t tcp_send_init(const cJSON *config, void **ctx)
{
    tcp_send_ctx_t *c = calloc(1, sizeof(tcp_send_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;
    c->sock = -1;

    const cJSON *j;
    j = cJSON_GetObjectItem(config, "host");
    if (cJSON_IsString(j)) strncpy(c->host, j->valuestring, sizeof(c->host) - 1);

    j = cJSON_GetObjectItem(config, "port");
    c->port = cJSON_IsNumber(j) ? (uint16_t)j->valueint : 0;

    ESP_LOGI(TAG, "tcp_send: host=%s port=%u", c->host, c->port);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t tcp_send_send(void *ctx, const message_envelope_t *msg)
{
    tcp_send_ctx_t *c = (tcp_send_ctx_t *)ctx;

    if (!c->connected) {
        esp_err_t err = tcp_connect(c);
        if (err != ESP_OK) return err;
    }

    size_t total_sent = 0;
    while (total_sent < msg->payload_len) {
        int sent = send(c->sock, msg->payload + total_sent,
                        msg->payload_len - total_sent, 0);
        if (sent < 0) {
            ESP_LOGW(TAG, "TCP send failed, reconnecting...");
            close(c->sock);
            c->sock = -1;
            c->connected = false;
            return ESP_FAIL;
        }
        total_sent += (size_t)sent;
    }

    ESP_LOGD(TAG, "Sent %u bytes to %s:%u", (unsigned)total_sent, c->host, c->port);
    return ESP_OK;
}

static void tcp_send_stop(void *ctx)
{
    tcp_send_ctx_t *c = (tcp_send_ctx_t *)ctx;
    if (c) {
        if (c->sock >= 0) close(c->sock);
        free(c);
    }
}

const module_descriptor_t tcp_send_descriptor = {
    .name = "tcp_send",
    .type = MODULE_EGRESS,
    .init = tcp_send_init,
    .send = tcp_send_send,
    .stop = tcp_send_stop,
};

