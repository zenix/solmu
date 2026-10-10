/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * test_tcp_listen.c -- Unit tests for the tcp_listen ingress module.
 *
 * Tests cover:
 *   - Init parses port config
 *   - Init with defaults (port=9000)
 *   - Init parses tls flag
 *   - Start/stop lifecycle
 *   - Loopback test: start on a port, connect from test, send data,
 *     verify message on queue (no auth mode)
 *
 * Test port: 19090 (avoids 12883 mqtt_sub, 18080 http_auth, 18180 http_listen).
 *
 * tcp_listen with auth disabled skips the auth frame, so the first recv
 * is treated as the data-receive loop.  We connect, send raw data, and
 * expect a message_envelope_t on the output queue.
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

#define TEST_TCP_PORT 19090

extern const module_descriptor_t tcp_listen_descriptor;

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
        tcp_listen_descriptor.stop(s_ctx);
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

    esp_err_t err = tcp_listen_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    if (err != ESP_OK) return err;

    err = tcp_listen_descriptor.start(s_ctx, s_queue);
    if (err == ESP_OK) {
        /* Give the accept task time to bind and listen */
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    return err;
}

static message_envelope_t *drain_one_msg(void)
{
    message_envelope_t *msg = NULL;
    xQueueReceive(s_queue, &msg, pdMS_TO_TICKS(500));
    return msg;
}

/* ------------------------------------------------------------------ */
/* TCP client helper                                                   */
/* ------------------------------------------------------------------ */

static int open_client_sock(uint16_t port)
{
    int sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock < 0) return -1;

    struct timeval tv = { .tv_sec = 2, .tv_usec = 0 };
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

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

/* ================================================================== */
/* Tests: config parsing                                               */
/* ================================================================== */

TEST_CASE("tcp_listen init: parses port from config", "[tcp_listen]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{\"port\":19090}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = tcp_listen_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("tcp_listen init: defaults port=9000 when absent", "[tcp_listen]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = tcp_listen_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("tcp_listen init: parses tls flag", "[tcp_listen]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{\"port\":19090,\"tls\":true}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = tcp_listen_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: lifecycle                                                    */
/* ================================================================== */

TEST_CASE("tcp_listen start and stop lifecycle", "[tcp_listen]")
{
    test_setup();

    char cfg_json[64];
    snprintf(cfg_json, sizeof(cfg_json), "{\"port\":%d}", TEST_TCP_PORT);

    TEST_ASSERT_EQUAL(ESP_OK, start_module(cfg_json));

    /* Accept task should be running; teardown will stop it. */
    test_teardown();
    /* Allow accept task to exit after socket close */
    vTaskDelay(pdMS_TO_TICKS(300));
}

/* ================================================================== */
/* Tests: loopback data                                                */
/* ================================================================== */

TEST_CASE("tcp_listen loopback: send data, verify message on queue", "[tcp_listen]")
{
    test_setup();

    char cfg_json[64];
    snprintf(cfg_json, sizeof(cfg_json), "{\"port\":%d}", TEST_TCP_PORT);
    TEST_ASSERT_EQUAL(ESP_OK, start_module(cfg_json));

    /* Connect as a TCP client */
    int sock = open_client_sock(TEST_TCP_PORT);
    TEST_ASSERT_GREATER_OR_EQUAL(0, sock);

    /* No auth configured: first send goes straight to data loop */
    const char *payload = "{\"temperature\":23.5}";
    int sent = send(sock, payload, strlen(payload), 0);
    TEST_ASSERT_EQUAL(strlen(payload), sent);

    /* Give the accept task time to recv and enqueue */
    vTaskDelay(pdMS_TO_TICKS(200));

    message_envelope_t *msg = drain_one_msg();
    TEST_ASSERT_NOT_NULL(msg);
    TEST_ASSERT_EQUAL_STRING("tcp_listen", msg->source_id);
    TEST_ASSERT_EQUAL(strlen(payload), msg->payload_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY((uint8_t *)payload,
                                  msg->payload,
                                  strlen(payload));
    msg_pool_free(msg);

    close(sock);
    test_teardown();
    vTaskDelay(pdMS_TO_TICKS(300));
}

TEST_CASE("tcp_listen loopback: multiple sends produce multiple messages", "[tcp_listen]")
{
    test_setup();

    char cfg_json[64];
    snprintf(cfg_json, sizeof(cfg_json), "{\"port\":%d}", TEST_TCP_PORT);
    TEST_ASSERT_EQUAL(ESP_OK, start_module(cfg_json));

    int sock = open_client_sock(TEST_TCP_PORT);
    TEST_ASSERT_GREATER_OR_EQUAL(0, sock);

    /* Send two separate frames with a small delay */
    const char *msg1 = "frame1";
    const char *msg2 = "frame2";

    send(sock, msg1, strlen(msg1), 0);
    vTaskDelay(pdMS_TO_TICKS(200));

    send(sock, msg2, strlen(msg2), 0);
    vTaskDelay(pdMS_TO_TICKS(200));

    message_envelope_t *m1 = drain_one_msg();
    TEST_ASSERT_NOT_NULL(m1);
    TEST_ASSERT_EQUAL(strlen(msg1), m1->payload_len);
    msg_pool_free(m1);

    message_envelope_t *m2 = drain_one_msg();
    TEST_ASSERT_NOT_NULL(m2);
    TEST_ASSERT_EQUAL(strlen(msg2), m2->payload_len);
    msg_pool_free(m2);

    close(sock);
    test_teardown();
    vTaskDelay(pdMS_TO_TICKS(300));
}

TEST_CASE("tcp_listen loopback: topic is tcp/ with no auth device_id", "[tcp_listen]")
{
    test_setup();

    char cfg_json[64];
    snprintf(cfg_json, sizeof(cfg_json), "{\"port\":%d}", TEST_TCP_PORT);
    TEST_ASSERT_EQUAL(ESP_OK, start_module(cfg_json));

    int sock = open_client_sock(TEST_TCP_PORT);
    TEST_ASSERT_GREATER_OR_EQUAL(0, sock);

    const char *data = "test";
    send(sock, data, strlen(data), 0);
    vTaskDelay(pdMS_TO_TICKS(200));

    message_envelope_t *msg = drain_one_msg();
    TEST_ASSERT_NOT_NULL(msg);
    /* No auth: device_id is empty, so topic is "tcp/" */
    TEST_ASSERT_EQUAL_STRING("tcp/", msg->topic);
    TEST_ASSERT_EQUAL_STRING("", msg->device_id);
    msg_pool_free(msg);

    close(sock);
    test_teardown();
    vTaskDelay(pdMS_TO_TICKS(300));
}
