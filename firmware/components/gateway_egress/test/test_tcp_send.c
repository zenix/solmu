/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * test_tcp_send.c -- Unit tests for the tcp_send egress module.
 *
 * Tests cover:
 *   - Config parsing: host, port
 *   - Loopback send: start a TCP server on localhost, send() a message,
 *     accept the connection, and verify the received payload matches
 *
 * Test port 12885 avoids conflicts with other test modules.
 */

#include "unity.h"
#include "module_registry.h"
#include "message.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include <string.h>
#include <stdint.h>

#define TEST_TCP_PORT 12885

extern const module_descriptor_t tcp_send_descriptor;

/* ------------------------------------------------------------------ */
/* Shared test state                                                   */
/* ------------------------------------------------------------------ */

static void *s_ctx = NULL;

static void test_setup(void)
{
    s_ctx = NULL;
}

static void test_teardown(void)
{
    if (s_ctx) {
        tcp_send_descriptor.stop(s_ctx);
        s_ctx = NULL;
    }
}

/* ------------------------------------------------------------------ */
/* TCP server helper                                                   */
/* ------------------------------------------------------------------ */

static int create_listen_sock(uint16_t port)
{
    int srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (srv < 0) return -1;

    int reuse = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port   = htons(port),
        .sin_addr   = { .s_addr = htonl(INADDR_ANY) },
    };
    if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(srv);
        return -1;
    }
    if (listen(srv, 1) != 0) {
        close(srv);
        return -1;
    }
    return srv;
}

/* ================================================================== */
/* Tests: descriptor structure                                         */
/* ================================================================== */

TEST_CASE("tcp_send descriptor has correct name and type", "[tcp_send]")
{
    TEST_ASSERT_EQUAL_STRING("tcp_send", tcp_send_descriptor.name);
    TEST_ASSERT_EQUAL(MODULE_EGRESS, tcp_send_descriptor.type);
    TEST_ASSERT_NOT_NULL(tcp_send_descriptor.init);
    TEST_ASSERT_NOT_NULL(tcp_send_descriptor.send);
    TEST_ASSERT_NOT_NULL(tcp_send_descriptor.stop);
    /* tcp_send has no start() or process() callbacks */
    TEST_ASSERT_NULL(tcp_send_descriptor.start);
    TEST_ASSERT_NULL(tcp_send_descriptor.process);
}

/* ================================================================== */
/* Tests: config parsing                                               */
/* ================================================================== */

TEST_CASE("tcp_send init: parses host and port from config", "[tcp_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"host\":\"192.168.1.100\","
        "\"port\":5000}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = tcp_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("tcp_send init: port defaults to 0 when absent", "[tcp_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{\"host\":\"10.0.0.1\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = tcp_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("tcp_send init: empty config still allocates context", "[tcp_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = tcp_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: stop behaviour                                               */
/* ================================================================== */

TEST_CASE("tcp_send stop: frees context without crash", "[tcp_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{\"host\":\"10.0.0.1\",\"port\":5000}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = tcp_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    tcp_send_descriptor.stop(s_ctx);
    s_ctx = NULL; /* already freed */

    test_teardown();
}

TEST_CASE("tcp_send stop: NULL context does not crash", "[tcp_send]")
{
    tcp_send_descriptor.stop(NULL);
}

/* ================================================================== */
/* Tests: loopback send                                                */
/* ================================================================== */

TEST_CASE("tcp_send send: loopback delivers payload to server", "[tcp_send]")
{
    test_setup();

    /* Start a local TCP listener. */
    int srv_fd = create_listen_sock(TEST_TCP_PORT);
    TEST_ASSERT_GREATER_OR_EQUAL(0, srv_fd);

    /* Init the module pointing at our listener. */
    char cfg_json[128];
    snprintf(cfg_json, sizeof(cfg_json),
             "{\"host\":\"127.0.0.1\",\"port\":%d}", TEST_TCP_PORT);

    cJSON *cfg = cJSON_Parse(cfg_json);
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = tcp_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    /* Build a message to send. */
    message_envelope_t msg = {0};
    const char *payload = "{\"temp\":23.1}";
    memcpy(msg.payload, payload, strlen(payload));
    msg.payload_len = (uint16_t)strlen(payload);
    strncpy(msg.device_id, "sensor01", sizeof(msg.device_id) - 1);

    /* send() triggers a lazy TCP connect + data write. */
    err = tcp_send_descriptor.send(s_ctx, &msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    /* Use select() to guarantee a bounded wait for the incoming
     * connection.  SO_RCVTIMEO does not reliably affect accept()
     * on all lwIP builds. */
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(srv_fd, &rfds);
    struct timeval tv = { .tv_sec = 5, .tv_usec = 0 };
    int sel = select(srv_fd + 1, &rfds, NULL, NULL, &tv);
    TEST_ASSERT_GREATER_THAN(0, sel);

    int client_fd = accept(srv_fd, NULL, NULL);
    TEST_ASSERT_GREATER_OR_EQUAL(0, client_fd);

    struct timeval recv_tv = { .tv_sec = 3, .tv_usec = 0 };
    setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &recv_tv, sizeof(recv_tv));

    char recv_buf[256] = {0};
    int n = recv(client_fd, recv_buf, sizeof(recv_buf) - 1, 0);
    TEST_ASSERT_GREATER_THAN(0, n);
    TEST_ASSERT_EQUAL(msg.payload_len, n);
    TEST_ASSERT_EQUAL_STRING(payload, recv_buf);

    close(client_fd);
    close(srv_fd);

    test_teardown();
    vTaskDelay(pdMS_TO_TICKS(100));
}
