/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * test_http_auth.c — Unit and integration tests for the http_listen
 * ingress module with the new http_auth_helper credential verification.
 *
 * Tests cover:
 *   - Bearer token with valid PSK device → 200 + DEV_FLAG_AUTHENTICATED
 *   - Bearer token with wrong secret → 401
 *   - Bearer token without X-Device-Id → 401
 *   - Basic auth with valid credentials → 200
 *   - Basic auth with wrong credentials → 401
 *   - Basic auth with malformed base64 → 401
 *   - X-Device-Id + X-Device-Token with valid creds → 200
 *   - X-Device-Id + X-Device-Token with wrong creds → 401
 *   - X-Device-Id only (no credential) → 403
 *   - No auth headers → 403
 *   - Unknown device ID → 403
 *
 * Each test uses a loopback HTTP connection to 127.0.0.1:18080.
 * The http_listen accept task runs via httpd in a separate FreeRTOS task.
 *
 * Auth entries are now provided via the "auth" object in the module config
 * JSON, keyed by device_id.  The device registry is no longer involved in
 * authentication.
 */

#include "unity.h"
#include "message.h"
#include "dead_letter.h"
#include "module_registry.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "lwip/sockets.h"
#include <string.h>
#include <stdio.h>
#include <stdint.h>

#define TEST_HTTP_PORT 18080

extern const module_descriptor_t http_listen_descriptor;

/* ------------------------------------------------------------------ */
/* Simple HTTP request builder + sender over raw TCP                    */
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

/*
 * Send a POST request and return the HTTP status code.
 * hdrs is a string of extra headers (each terminated with \r\n), or NULL.
 * body is the POST body, or NULL.
 */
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

    /* Parse status code from "HTTP/1.1 NNN ..." */
    int status = 0;
    if (sscanf(resp_buf, "HTTP/%*d.%*d %d", &status) != 1) return -1;
    return status;
}

/* ------------------------------------------------------------------ */
/* Test state & helpers                                                */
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

/*
 * Parse config JSON (which must include an "auth" object), call init()
 * and start(), then wait 150 ms for httpd to bind the port.
 */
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

/* Drain pipeline queue and return the first message (caller must free) */
static message_envelope_t *drain_one_msg(void)
{
    message_envelope_t *msg = NULL;
    xQueueReceive(s_queue, &msg, pdMS_TO_TICKS(300));
    return msg;
}

/* ================================================================== */
/* Tests: Bearer token                                                 */
/* ================================================================== */

TEST_CASE("http_auth Bearer token with valid PSK → 200 + authenticated", "[http_auth]")
{
    test_setup();
    TEST_ASSERT_EQUAL(ESP_OK,
        start_module("{\"port\":18080,\"uri\":\"/ingest\","
                     "\"auth\":{\"dev1\":{\"method\":\"psk\",\"psk\":\"secret123\"}}}"));

    char resp[256];
    int status = http_post(TEST_HTTP_PORT, "/ingest",
        "X-Device-Id: dev1\r\nAuthorization: Bearer secret123\r\n",
        "{\"v\":1}", resp, sizeof(resp));
    TEST_ASSERT_EQUAL(200, status);

    message_envelope_t *msg = drain_one_msg();
    TEST_ASSERT_NOT_NULL(msg);
    TEST_ASSERT_EQUAL_STRING("dev1", msg->device_id);
    TEST_ASSERT_TRUE((msg->device_flags & DEV_FLAG_AUTHENTICATED) != 0);
    TEST_ASSERT_TRUE((msg->device_flags & DEV_FLAG_KNOWN_DEVICE) != 0);
    msg_pool_free(msg);

    test_teardown();
}

TEST_CASE("http_auth Bearer token with wrong secret → 401", "[http_auth]")
{
    test_setup();
    TEST_ASSERT_EQUAL(ESP_OK,
        start_module("{\"port\":18080,\"uri\":\"/ingest\","
                     "\"auth\":{\"dev1\":{\"method\":\"psk\",\"psk\":\"secret123\"}}}"));

    char resp[256];
    int status = http_post(TEST_HTTP_PORT, "/ingest",
        "X-Device-Id: dev1\r\nAuthorization: Bearer wrongpass\r\n",
        "{\"v\":1}", resp, sizeof(resp));
    TEST_ASSERT_EQUAL(401, status);

    TEST_ASSERT_NULL(drain_one_msg());
    test_teardown();
}

TEST_CASE("http_auth Bearer token without X-Device-Id → 401", "[http_auth]")
{
    test_setup();
    TEST_ASSERT_EQUAL(ESP_OK,
        start_module("{\"port\":18080,\"uri\":\"/ingest\","
                     "\"auth\":{\"dev1\":{\"method\":\"psk\",\"psk\":\"secret123\"}}}"));

    char resp[256];
    int status = http_post(TEST_HTTP_PORT, "/ingest",
        "Authorization: Bearer secret123\r\n",
        "{\"v\":1}", resp, sizeof(resp));
    TEST_ASSERT_EQUAL(401, status);

    test_teardown();
}

/* ================================================================== */
/* Tests: Basic auth                                                   */
/* ================================================================== */

TEST_CASE("http_auth Basic auth with valid credentials → 200", "[http_auth]")
{
    test_setup();
    TEST_ASSERT_EQUAL(ESP_OK,
        start_module("{\"port\":18080,\"uri\":\"/ingest\","
                     "\"auth\":{\"dev1\":{\"method\":\"token\",\"token\":\"mytoken\"}}}"));

    /* base64("dev1:mytoken") = "ZGV2MTpteXRva2Vu" */
    char resp[256];
    int status = http_post(TEST_HTTP_PORT, "/ingest",
        "Authorization: Basic ZGV2MTpteXRva2Vu\r\n",
        "{\"v\":1}", resp, sizeof(resp));
    TEST_ASSERT_EQUAL(200, status);

    message_envelope_t *msg = drain_one_msg();
    TEST_ASSERT_NOT_NULL(msg);
    TEST_ASSERT_EQUAL_STRING("dev1", msg->device_id);
    TEST_ASSERT_TRUE((msg->device_flags & DEV_FLAG_AUTHENTICATED) != 0);
    msg_pool_free(msg);

    test_teardown();
}

TEST_CASE("http_auth Basic auth with wrong credentials → 401", "[http_auth]")
{
    test_setup();
    TEST_ASSERT_EQUAL(ESP_OK,
        start_module("{\"port\":18080,\"uri\":\"/ingest\","
                     "\"auth\":{\"dev1\":{\"method\":\"token\",\"token\":\"mytoken\"}}}"));

    /* base64("dev1:wrongtoken") = "ZGV2MTp3cm9uZ3Rva2Vu" */
    char resp[256];
    int status = http_post(TEST_HTTP_PORT, "/ingest",
        "Authorization: Basic ZGV2MTp3cm9uZ3Rva2Vu\r\n",
        "{\"v\":1}", resp, sizeof(resp));
    TEST_ASSERT_EQUAL(401, status);

    test_teardown();
}

/* ================================================================== */
/* Tests: Basic auth with userpass method                               */
/* ================================================================== */

TEST_CASE("http_auth Basic auth with userpass method → 200 + authenticated", "[http_auth]")
{
    test_setup();
    TEST_ASSERT_EQUAL(ESP_OK,
        start_module("{\"port\":18080,\"uri\":\"/ingest\","
                     "\"auth\":{\"dev1\":{\"method\":\"userpass\","
                     "\"username\":\"dev1\",\"password\":\"mypass\"}}}"));

    /* base64("dev1:mypass") = "ZGV2MTpteXBhc3M=" */
    char resp[256];
    int status = http_post(TEST_HTTP_PORT, "/ingest",
        "Authorization: Basic ZGV2MTpteXBhc3M=\r\n",
        "{\"v\":1}", resp, sizeof(resp));
    TEST_ASSERT_EQUAL(200, status);

    message_envelope_t *msg = drain_one_msg();
    TEST_ASSERT_NOT_NULL(msg);
    TEST_ASSERT_EQUAL_STRING("dev1", msg->device_id);
    TEST_ASSERT_TRUE((msg->device_flags & DEV_FLAG_AUTHENTICATED) != 0);
    msg_pool_free(msg);

    test_teardown();
}

TEST_CASE("http_auth Basic auth with userpass method wrong password → 401", "[http_auth]")
{
    test_setup();
    TEST_ASSERT_EQUAL(ESP_OK,
        start_module("{\"port\":18080,\"uri\":\"/ingest\","
                     "\"auth\":{\"dev1\":{\"method\":\"userpass\","
                     "\"username\":\"dev1\",\"password\":\"mypass\"}}}"));

    /* base64("dev1:wrongpass") = "ZGV2MTp3cm9uZ3Bhc3M=" */
    char resp[256];
    int status = http_post(TEST_HTTP_PORT, "/ingest",
        "Authorization: Basic ZGV2MTp3cm9uZ3Bhc3M=\r\n",
        "{\"v\":1}", resp, sizeof(resp));
    TEST_ASSERT_EQUAL(401, status);

    TEST_ASSERT_NULL(drain_one_msg());
    test_teardown();
}

TEST_CASE("http_auth Bearer token with userpass method → 200", "[http_auth]")
{
    test_setup();
    TEST_ASSERT_EQUAL(ESP_OK,
        start_module("{\"port\":18080,\"uri\":\"/ingest\","
                     "\"auth\":{\"dev1\":{\"method\":\"userpass\","
                     "\"username\":\"dev1\",\"password\":\"secret\"}}}"));

    /* Bearer: sends password as token, device identified by X-Device-Id */
    char resp[256];
    int status = http_post(TEST_HTTP_PORT, "/ingest",
        "X-Device-Id: dev1\r\nAuthorization: Bearer secret\r\n",
        "{\"v\":1}", resp, sizeof(resp));
    TEST_ASSERT_EQUAL(200, status);

    message_envelope_t *msg = drain_one_msg();
    TEST_ASSERT_NOT_NULL(msg);
    TEST_ASSERT_EQUAL_STRING("dev1", msg->device_id);
    msg_pool_free(msg);

    test_teardown();
}

/* ================================================================== */
/* Tests: X-Device-Id + X-Device-Token                                 */
/* ================================================================== */

TEST_CASE("http_auth X-Device-Id + X-Device-Token with valid creds → 200", "[http_auth]")
{
    test_setup();
    TEST_ASSERT_EQUAL(ESP_OK,
        start_module("{\"port\":18080,\"uri\":\"/ingest\","
                     "\"auth\":{\"dev1\":{\"method\":\"psk\",\"psk\":\"secret123\"}}}"));

    char resp[256];
    int status = http_post(TEST_HTTP_PORT, "/ingest",
        "X-Device-Id: dev1\r\nX-Device-Token: secret123\r\n",
        "{\"v\":1}", resp, sizeof(resp));
    TEST_ASSERT_EQUAL(200, status);

    message_envelope_t *msg = drain_one_msg();
    TEST_ASSERT_NOT_NULL(msg);
    TEST_ASSERT_EQUAL_STRING("dev1", msg->device_id);
    TEST_ASSERT_TRUE((msg->device_flags & DEV_FLAG_AUTHENTICATED) != 0);
    msg_pool_free(msg);

    test_teardown();
}

TEST_CASE("http_auth X-Device-Id + X-Device-Token with wrong creds → 401", "[http_auth]")
{
    test_setup();
    TEST_ASSERT_EQUAL(ESP_OK,
        start_module("{\"port\":18080,\"uri\":\"/ingest\","
                     "\"auth\":{\"dev1\":{\"method\":\"psk\",\"psk\":\"secret123\"}}}"));

    char resp[256];
    int status = http_post(TEST_HTTP_PORT, "/ingest",
        "X-Device-Id: dev1\r\nX-Device-Token: wrongpass\r\n",
        "{\"v\":1}", resp, sizeof(resp));
    TEST_ASSERT_EQUAL(401, status);

    test_teardown();
}

/* ================================================================== */
/* Tests: X-Device-Id only (no credential)                             */
/* ================================================================== */

TEST_CASE("http_auth X-Device-Id only (no credential) → 403", "[http_auth]")
{
    test_setup();
    TEST_ASSERT_EQUAL(ESP_OK,
        start_module("{\"port\":18080,\"uri\":\"/ingest\","
                     "\"auth\":{\"dev1\":{\"method\":\"psk\",\"psk\":\"secret123\"}}}"));

    char resp[256];
    int status = http_post(TEST_HTTP_PORT, "/ingest",
        "X-Device-Id: dev1\r\n",
        "{\"v\":1}", resp, sizeof(resp));
    TEST_ASSERT_EQUAL(403, status);

    test_teardown();
}

/* ================================================================== */
/* Tests: Edge cases                                                   */
/* ================================================================== */

TEST_CASE("http_auth no auth headers at all → 403", "[http_auth]")
{
    test_setup();
    TEST_ASSERT_EQUAL(ESP_OK,
        start_module("{\"port\":18080,\"uri\":\"/ingest\","
                     "\"auth\":{\"dev1\":{\"method\":\"psk\",\"psk\":\"secret123\"}}}"));

    char resp[256];
    int status = http_post(TEST_HTTP_PORT, "/ingest",
        NULL,
        "{\"v\":1}", resp, sizeof(resp));
    TEST_ASSERT_EQUAL(403, status);

    test_teardown();
}

TEST_CASE("http_auth unknown device ID → 403", "[http_auth]")
{
    test_setup();
    /* Auth store has no entries for "nonexistent" */
    TEST_ASSERT_EQUAL(ESP_OK,
        start_module("{\"port\":18080,\"uri\":\"/ingest\","
                     "\"auth\":{\"dev1\":{\"method\":\"psk\",\"psk\":\"secret123\"}}}"));

    char resp[256];
    int status = http_post(TEST_HTTP_PORT, "/ingest",
        "X-Device-Id: nonexistent\r\nX-Device-Token: whatever\r\n",
        "{\"v\":1}", resp, sizeof(resp));
    TEST_ASSERT_EQUAL(403, status);

    test_teardown();
}
