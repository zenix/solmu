/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * test_http_listen.c -- Unit tests for the http_listen ingress module.
 *
 * Tests cover:
 *   - Init parses port and uri from config JSON
 *   - Init with defaults (no port/uri specified)
 *   - Start/stop lifecycle
 *   - Loopback POST: data arrives on the output queue with correct fields
 *   - Loopback POST without auth: message has empty device_id
 *
 * Uses loopback HTTP on 127.0.0.1:18180 (avoids 18080 used by test_http_auth).
 */

#include "unity.h"
#include "module_registry.h"
#include "message.h"
#include "dead_letter.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "lwip/sockets.h"
#include <string.h>
#include <stdio.h>
#include <stdint.h>

#define TEST_HTTP_LISTEN_PORT 18180

extern const module_descriptor_t http_listen_descriptor;

/* ------------------------------------------------------------------ */
/* Simple HTTP POST helper (raw TCP)                                   */
/* ------------------------------------------------------------------ */

static int open_client_sock(uint16_t port)
{
    int sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock < 0) return -1;

    struct timeval tv = { .tv_sec = 2, .tv_usec = 0 };
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port   = htons(port),
    };
    inet_aton("127.0.0.1", &addr.sin_addr);

    if (connect(sock, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(sock);
        return -1;
    }
    return sock;
}

static int http_post(uint16_t port, const char *uri,
                     const char *hdrs, const char *body,
                     char *resp_buf, int resp_buf_size)
{
    int sock = open_client_sock(port);
    if (sock < 0) return -1;

    const char *b = body ? body : "";
    int body_len = (int)strlen(b);
    const char *h = hdrs ? hdrs : "";

    char req[512];
    int req_len = snprintf(req, sizeof(req),
        "POST %s HTTP/1.1\r\n"
        "Host: 127.0.0.1:%u\r\n"
        "Content-Length: %d\r\n"
        "%s"
        "\r\n"
        "%s",
        uri, port, body_len, h, b);

    send(sock, req, req_len, 0);

    int n = recv(sock, resp_buf, resp_buf_size - 1, 0);
    close(sock);

    if (n <= 0) return -1;
    resp_buf[n] = '\0';

    int status = 0;
    if (sscanf(resp_buf, "HTTP/%*d.%*d %d", &status) != 1) return -1;
    return status;
}

/* ------------------------------------------------------------------ */
/* Test state                                                          */
/* ------------------------------------------------------------------ */

static void        *s_ctx   = NULL;
static QueueHandle_t s_queue = NULL;

static void test_setup(void)
{
    msg_pool_init();
    dlq_init();
    dlq_clear();
    s_queue = xQueueCreate(8, sizeof(message_envelope_t *));
    s_ctx   = NULL;
}

static void test_teardown(void)
{
    if (s_ctx) {
        http_listen_descriptor.stop(s_ctx);
        s_ctx = NULL;
    }
    if (s_queue) {
        message_envelope_t *m = NULL;
        while (xQueueReceive(s_queue, &m, 0) == pdTRUE) {
            if (m) msg_pool_free(m);
        }
        vQueueDelete(s_queue);
        s_queue = NULL;
    }
}

static esp_err_t start_module(const char *config_json)
{
    cJSON *cfg = cJSON_Parse(config_json);
    if (!cfg) return ESP_ERR_INVALID_ARG;

    esp_err_t err = http_listen_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    if (err != ESP_OK) return err;

    err = http_listen_descriptor.start(s_ctx, s_queue);
    if (err == ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(150));
    }
    return err;
}

static message_envelope_t *drain_one_msg(void)
{
    message_envelope_t *msg = NULL;
    xQueueReceive(s_queue, &msg, pdMS_TO_TICKS(300));
    return msg;
}

/* ================================================================== */
/* Tests: config parsing                                               */
/* ================================================================== */

TEST_CASE("http_listen init: parses port and uri from config", "[http_listen]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{\"port\":18180,\"uri\":\"/data\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_listen_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("http_listen init: defaults port=8080 uri=/ingest", "[http_listen]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = http_listen_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    /* Module was allocated successfully with defaults; just verify init OK */
    test_teardown();
}

/* ================================================================== */
/* Tests: start/stop lifecycle                                         */
/* ================================================================== */

TEST_CASE("http_listen start and stop lifecycle", "[http_listen]")
{
    test_setup();

    char cfg_json[128];
    snprintf(cfg_json, sizeof(cfg_json),
             "{\"port\":%d,\"uri\":\"/ingest\"}", TEST_HTTP_LISTEN_PORT);

    TEST_ASSERT_EQUAL(ESP_OK, start_module(cfg_json));

    /* Server should be running; stop should succeed without crash */
    test_teardown();
}

/* ================================================================== */
/* Tests: loopback POST                                                */
/* ================================================================== */

TEST_CASE("http_listen POST: data arrives on queue with correct fields", "[http_listen]")
{
    test_setup();

    char cfg_json[128];
    snprintf(cfg_json, sizeof(cfg_json),
             "{\"port\":%d,\"uri\":\"/ingest\"}", TEST_HTTP_LISTEN_PORT);
    TEST_ASSERT_EQUAL(ESP_OK, start_module(cfg_json));

    char resp[256];
    int status = http_post(TEST_HTTP_LISTEN_PORT, "/ingest",
                           NULL, "{\"temp\":22}", resp, sizeof(resp));
    TEST_ASSERT_EQUAL(200, status);

    message_envelope_t *msg = drain_one_msg();
    TEST_ASSERT_NOT_NULL(msg);
    TEST_ASSERT_EQUAL_STRING("http_listen", msg->source_id);
    TEST_ASSERT_EQUAL_STRING("http/ingest", msg->topic);
    TEST_ASSERT_GREATER_THAN(0, msg->payload_len);
    /* Payload should contain the body we sent */
    TEST_ASSERT_EQUAL_UINT8_ARRAY((uint8_t *)"{\"temp\":22}",
                                  msg->payload,
                                  strlen("{\"temp\":22}"));
    msg_pool_free(msg);

    test_teardown();
}

TEST_CASE("http_listen POST: no-auth mode leaves device_id empty", "[http_listen]")
{
    test_setup();

    char cfg_json[128];
    snprintf(cfg_json, sizeof(cfg_json),
             "{\"port\":%d,\"uri\":\"/ingest\"}", TEST_HTTP_LISTEN_PORT);
    TEST_ASSERT_EQUAL(ESP_OK, start_module(cfg_json));

    char resp[256];
    int status = http_post(TEST_HTTP_LISTEN_PORT, "/ingest",
                           NULL, "hello", resp, sizeof(resp));
    TEST_ASSERT_EQUAL(200, status);

    message_envelope_t *msg = drain_one_msg();
    TEST_ASSERT_NOT_NULL(msg);
    /* Without auth config, device_id remains empty */
    TEST_ASSERT_EQUAL_STRING("", msg->device_id);
    msg_pool_free(msg);

    test_teardown();
}

TEST_CASE("http_listen POST: custom uri routed correctly", "[http_listen]")
{
    test_setup();

    char cfg_json[128];
    snprintf(cfg_json, sizeof(cfg_json),
             "{\"port\":%d,\"uri\":\"/sensor\"}", TEST_HTTP_LISTEN_PORT);
    TEST_ASSERT_EQUAL(ESP_OK, start_module(cfg_json));

    char resp[256];
    int status = http_post(TEST_HTTP_LISTEN_PORT, "/sensor",
                           NULL, "{\"v\":1}", resp, sizeof(resp));
    TEST_ASSERT_EQUAL(200, status);

    message_envelope_t *msg = drain_one_msg();
    TEST_ASSERT_NOT_NULL(msg);
    TEST_ASSERT_EQUAL_STRING("http/sensor", msg->topic);
    msg_pool_free(msg);

    test_teardown();
}
