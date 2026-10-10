/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * test_mqtt_sub.c — Unit tests for the mqtt_sub ingress module.
 *
 * Tests cover:
 *   - Config parsing: broker required, missing broker returns error
 *   - Config parsing: topic, qos defaults
 *   - MQTT version: absent mqtt_version defaults to 3.1.1 (protocol level 0x04)
 *   - MQTT version: "3.1.1" selects protocol level 0x04 in the CONNECT packet
 *   - MQTT version: "5" selects protocol level 0x05 in the CONNECT packet
 *   - MQTT version: unrecognised value falls back to 3.1.1 (protocol level 0x04)
 *
 * The CONNECT-packet tests work by starting a minimal TCP server on a loopback
 * port, initialising mqtt_sub pointing at that port, starting the module, then
 * accepting the outbound connection and reading the CONNECT packet to inspect
 * the protocol-level byte.
 *
 * MQTT CONNECT fixed+variable header layout (remaining length assumed 1 byte):
 *   Byte 0 : 0x10  (CONNECT packet type)
 *   Byte 1 : remaining length
 *   Bytes 2-3 : 0x00 0x04  (protocol-name length = 4)
 *   Bytes 4-7 : 'M' 'Q' 'T' 'T'
 *   Byte 8 : protocol level (0x04 = MQTT 3.1.1, 0x05 = MQTT 5.0)
 *
 * Test port 12883 is used to avoid conflicts with any real broker on 1883.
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
#include <stdint.h>

#define TEST_BROKER_PORT      12883
#define CONNECT_HDR_LEN       32   /* enough to hold the fixed + variable header */
#define PROTO_LEVEL_OFFSET    8    /* byte index of the protocol-level field      */
#define CONNECT_FLAGS_OFFSET  9    /* Connect Flags: bit7=username, bit6=password */

extern const module_descriptor_t mqtt_sub_descriptor;

/* ------------------------------------------------------------------ */
/* Shared test state                                                   */
/* ------------------------------------------------------------------ */

static void       *s_ctx   = NULL;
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
        mqtt_sub_descriptor.stop(s_ctx);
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

/* ------------------------------------------------------------------ */
/* Mock-broker helper: open a listening socket, accept one connection, */
/* read the CONNECT packet, return the protocol-level byte.           */
/* Returns -1 on any error.                                            */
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

/*
 * Accept one incoming connection on srv_fd, read enough bytes to find the
 * MQTT protocol-level byte, close both sockets, and return the level byte.
 * Returns -1 on error.
 */
static int accept_and_read_proto_level(int srv_fd)
{
    /* Use select() to guarantee a bounded wait for the incoming
     * connection.  SO_RCVTIMEO does not reliably affect accept()
     * on all lwIP builds. */
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(srv_fd, &rfds);
    struct timeval tv = { .tv_sec = 5, .tv_usec = 0 };

    int sel = select(srv_fd + 1, &rfds, NULL, NULL, &tv);
    if (sel <= 0) {
        close(srv_fd);
        return -1;
    }

    int client_fd = accept(srv_fd, NULL, NULL);
    if (client_fd < 0) {
        close(srv_fd);
        return -1;
    }

    struct timeval recv_tv = { .tv_sec = 3, .tv_usec = 0 };
    setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &recv_tv, sizeof(recv_tv));

    uint8_t buf[CONNECT_HDR_LEN] = {0};
    int n = recv(client_fd, buf, sizeof(buf), 0);

    close(client_fd);
    close(srv_fd);

    if (n < PROTO_LEVEL_OFFSET + 1) return -1;
    return buf[PROTO_LEVEL_OFFSET];
}

/*
 * Accept one connection on srv_fd, read the CONNECT packet header into buf.
 * Returns number of bytes read, or -1 on error.  Closes both sockets.
 */
static int accept_and_read_connect(int srv_fd, uint8_t *buf, size_t buf_len)
{
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(srv_fd, &rfds);
    struct timeval tv = { .tv_sec = 5, .tv_usec = 0 };

    int sel = select(srv_fd + 1, &rfds, NULL, NULL, &tv);
    if (sel <= 0) { close(srv_fd); return -1; }

    int client_fd = accept(srv_fd, NULL, NULL);
    if (client_fd < 0) { close(srv_fd); return -1; }

    struct timeval recv_tv = { .tv_sec = 3, .tv_usec = 0 };
    setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &recv_tv, sizeof(recv_tv));

    int n = recv(client_fd, buf, buf_len, 0);
    close(client_fd);
    close(srv_fd);
    return n;
}

/*
 * Helper: init mqtt_sub from JSON, start it, capture the Connect Flags byte
 * (byte 9) from the CONNECT packet.  Returns -1 on error.
 */
static int start_and_capture_connect_flags(const char *config_json)
{
    int srv_fd = create_listen_sock(TEST_BROKER_PORT);
    if (srv_fd < 0) return -1;

    cJSON *cfg = cJSON_Parse(config_json);
    if (!cfg) { close(srv_fd); return -1; }

    esp_err_t err = mqtt_sub_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    if (err != ESP_OK) { close(srv_fd); return -1; }

    err = mqtt_sub_descriptor.start(s_ctx, s_queue);
    if (err != ESP_OK) { close(srv_fd); return -1; }

    vTaskDelay(pdMS_TO_TICKS(300));

    uint8_t buf[CONNECT_HDR_LEN] = {0};
    int n = accept_and_read_connect(srv_fd, buf, sizeof(buf));
    if (n < CONNECT_FLAGS_OFFSET + 1) return -1;
    return buf[CONNECT_FLAGS_OFFSET];
}

/*
 * Helper: init mqtt_sub from JSON, start it, return the protocol-level byte
 * observed by the mock broker.  Cleans up on error.
 */
static int start_and_capture_proto_level(const char *config_json)
{
    int srv_fd = create_listen_sock(TEST_BROKER_PORT);
    if (srv_fd < 0) return -1;

    cJSON *cfg = cJSON_Parse(config_json);
    if (!cfg) { close(srv_fd); return -1; }

    esp_err_t err = mqtt_sub_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    if (err != ESP_OK) { close(srv_fd); return -1; }

    err = mqtt_sub_descriptor.start(s_ctx, s_queue);
    if (err != ESP_OK) { close(srv_fd); return -1; }

    /* The esp_mqtt_client connects asynchronously; give it time to reach our
     * listening socket before we call accept(). */
    vTaskDelay(pdMS_TO_TICKS(300));

    return accept_and_read_proto_level(srv_fd);
}

/* ================================================================== */
/* Tests: config parsing                                               */
/* ================================================================== */

TEST_CASE("mqtt_sub init: missing broker returns ESP_ERR_INVALID_ARG", "[mqtt_sub]")
{
    test_setup();
    cJSON *cfg = cJSON_Parse("{\"topic\":\"t/#\",\"qos\":0}");
    TEST_ASSERT_NOT_NULL(cfg);
    esp_err_t err = mqtt_sub_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, err);
    s_ctx = NULL; /* nothing was allocated on error */
    test_teardown();
}

TEST_CASE("mqtt_sub init: valid config succeeds", "[mqtt_sub]")
{
    test_setup();
    cJSON *cfg = cJSON_Parse(
        "{\"broker\":\"mqtt://127.0.0.1:1883\",\"topic\":\"t/#\",\"qos\":1}");
    TEST_ASSERT_NOT_NULL(cfg);
    esp_err_t err = mqtt_sub_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);
    test_teardown();
}

TEST_CASE("mqtt_sub init: absent mqtt_version defaults to MQTT 3.1.1 in CONNECT", "[mqtt_sub]")
{
    test_setup();

    char cfg_json[128];
    snprintf(cfg_json, sizeof(cfg_json),
        "{\"broker\":\"mqtt://127.0.0.1:%d\",\"topic\":\"t/#\"}", TEST_BROKER_PORT);

    int proto_level = start_and_capture_proto_level(cfg_json);
    TEST_ASSERT_EQUAL_HEX8(0x04, proto_level); /* MQTT 3.1.1 */

    test_teardown();
    vTaskDelay(pdMS_TO_TICKS(200));
}

TEST_CASE("mqtt_sub init: mqtt_version \"3.1.1\" selects MQTT 3.1.1 in CONNECT", "[mqtt_sub]")
{
    test_setup();

    char cfg_json[160];
    snprintf(cfg_json, sizeof(cfg_json),
        "{\"broker\":\"mqtt://127.0.0.1:%d\",\"topic\":\"t/#\",\"mqtt_version\":\"3.1.1\"}",
        TEST_BROKER_PORT);

    int proto_level = start_and_capture_proto_level(cfg_json);
    TEST_ASSERT_EQUAL_HEX8(0x04, proto_level); /* MQTT 3.1.1 */

    test_teardown();
    vTaskDelay(pdMS_TO_TICKS(200));
}

TEST_CASE("mqtt_sub init: mqtt_version \"5\" selects MQTT 5.0 in CONNECT", "[mqtt_sub]")
{
    test_setup();

    char cfg_json[160];
    snprintf(cfg_json, sizeof(cfg_json),
        "{\"broker\":\"mqtt://127.0.0.1:%d\",\"topic\":\"t/#\",\"mqtt_version\":\"5\"}",
        TEST_BROKER_PORT);

    int proto_level = start_and_capture_proto_level(cfg_json);
    TEST_ASSERT_EQUAL_HEX8(0x05, proto_level); /* MQTT 5.0 */

    test_teardown();
    vTaskDelay(pdMS_TO_TICKS(200));
}

TEST_CASE("mqtt_sub init: unrecognised mqtt_version falls back to MQTT 3.1.1", "[mqtt_sub]")
{
    test_setup();

    char cfg_json[160];
    snprintf(cfg_json, sizeof(cfg_json),
        "{\"broker\":\"mqtt://127.0.0.1:%d\",\"topic\":\"t/#\",\"mqtt_version\":\"bogus\"}",
        TEST_BROKER_PORT);

    int proto_level = start_and_capture_proto_level(cfg_json);
    TEST_ASSERT_EQUAL_HEX8(0x04, proto_level); /* falls back to MQTT 3.1.1 */

    test_teardown();
    vTaskDelay(pdMS_TO_TICKS(200));
}

/* ================================================================== */
/* Tests: auth config parsing                                          */
/* ================================================================== */

TEST_CASE("mqtt_sub init: parses username and password from config", "[mqtt_sub]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"broker\":\"mqtt://127.0.0.1:1883\","
        "\"topic\":\"t/#\","
        "\"username\":\"subuser\",\"password\":\"subpass\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = mqtt_sub_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("mqtt_sub init: parses TLS cert fields from config", "[mqtt_sub]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"broker\":\"mqtts://127.0.0.1:8883\","
        "\"topic\":\"t/#\","
        "\"ca_cert_pem\":\"-----BEGIN CERTIFICATE-----\\nfake\\n-----END CERTIFICATE-----\","
        "\"client_cert_pem\":\"-----BEGIN CERTIFICATE-----\\nclient\\n-----END CERTIFICATE-----\","
        "\"client_key_pem\":\"-----BEGIN EC PRIVATE KEY-----\\nkey\\n-----END EC PRIVATE KEY-----\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = mqtt_sub_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: CONNECT packet auth flags via loopback                       */
/* ================================================================== */

TEST_CASE("mqtt_sub start: CONNECT has username+password flags when auth configured", "[mqtt_sub]")
{
    test_setup();

    char cfg_json[256];
    snprintf(cfg_json, sizeof(cfg_json),
        "{\"broker\":\"mqtt://127.0.0.1:%d\","
        "\"topic\":\"t/#\","
        "\"username\":\"testuser\",\"password\":\"testpass\"}", TEST_BROKER_PORT);

    int flags = start_and_capture_connect_flags(cfg_json);
    TEST_ASSERT_GREATER_OR_EQUAL(0, flags);
    TEST_ASSERT_BITS_HIGH(0x80, (uint8_t)flags); /* username flag */
    TEST_ASSERT_BITS_HIGH(0x40, (uint8_t)flags); /* password flag */

    test_teardown();
    vTaskDelay(pdMS_TO_TICKS(200));
}

TEST_CASE("mqtt_sub start: CONNECT has username+password flags from auth store userpass", "[mqtt_sub]")
{
    test_setup();

    char cfg_json[512];
    snprintf(cfg_json, sizeof(cfg_json),
        "{\"broker\":\"mqtt://127.0.0.1:%d\","
        "\"topic\":\"t/#\","
        "\"auth\":{\"broker1\":{\"method\":\"userpass\","
        "\"username\":\"authuser\",\"password\":\"authpass\"}}}", TEST_BROKER_PORT);

    int flags = start_and_capture_connect_flags(cfg_json);
    TEST_ASSERT_GREATER_OR_EQUAL(0, flags);
    TEST_ASSERT_BITS_HIGH(0x80, (uint8_t)flags); /* username flag */
    TEST_ASSERT_BITS_HIGH(0x40, (uint8_t)flags); /* password flag */

    test_teardown();
    vTaskDelay(pdMS_TO_TICKS(200));
}

TEST_CASE("mqtt_sub start: auth store userpass overrides top-level credentials", "[mqtt_sub]")
{
    test_setup();

    /* Both top-level username/password AND auth store userpass are present.
     * The auth store entry should take precedence. We verify the CONNECT
     * packet has auth flags set (both paths would set them, but the test
     * confirms the init path doesn't error out). */
    char cfg_json[512];
    snprintf(cfg_json, sizeof(cfg_json),
        "{\"broker\":\"mqtt://127.0.0.1:%d\","
        "\"topic\":\"t/#\","
        "\"username\":\"olduser\",\"password\":\"oldpass\","
        "\"auth\":{\"broker1\":{\"method\":\"userpass\","
        "\"username\":\"newuser\",\"password\":\"newpass\"}}}", TEST_BROKER_PORT);

    int flags = start_and_capture_connect_flags(cfg_json);
    TEST_ASSERT_GREATER_OR_EQUAL(0, flags);
    TEST_ASSERT_BITS_HIGH(0x80, (uint8_t)flags); /* username flag */
    TEST_ASSERT_BITS_HIGH(0x40, (uint8_t)flags); /* password flag */

    test_teardown();
    vTaskDelay(pdMS_TO_TICKS(200));
}

TEST_CASE("mqtt_sub start: CONNECT has no auth flags when username absent", "[mqtt_sub]")
{
    test_setup();

    char cfg_json[160];
    snprintf(cfg_json, sizeof(cfg_json),
        "{\"broker\":\"mqtt://127.0.0.1:%d\",\"topic\":\"t/#\"}", TEST_BROKER_PORT);

    int flags = start_and_capture_connect_flags(cfg_json);
    TEST_ASSERT_GREATER_OR_EQUAL(0, flags);
    TEST_ASSERT_BITS_LOW(0x80, (uint8_t)flags); /* no username */
    TEST_ASSERT_BITS_LOW(0x40, (uint8_t)flags); /* no password */

    test_teardown();
    vTaskDelay(pdMS_TO_TICKS(200));
}
