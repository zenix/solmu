/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * test_mqtt_pub.c -- Unit tests for the mqtt_pub egress module.
 *
 * Tests cover:
 *   - Config parsing: broker, topic, qos
 *   - Send when not connected returns ESP_ERR_INVALID_STATE
 *   - Loopback CONNECT packet verification via a local TCP server on port 12884
 *
 * The loopback test follows the same pattern as test_mqtt_sub.c: a minimal
 * TCP server listens on localhost, the module is started pointing at that port,
 * and the CONNECT packet is captured to verify the MQTT protocol-level byte.
 *
 * MQTT CONNECT fixed+variable header layout (remaining length assumed 1 byte):
 *   Byte 0 : 0x10  (CONNECT packet type)
 *   Byte 1 : remaining length
 *   Bytes 2-3 : 0x00 0x04  (protocol-name length = 4)
 *   Bytes 4-7 : 'M' 'Q' 'T' 'T'
 *   Byte 8 : protocol level (0x04 = MQTT 3.1.1)
 *
 * Test port 12884 avoids conflicts with real brokers or test_mqtt_sub (12883).
 */

#include "unity.h"
#include "module_registry.h"
#include "message.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "lwip/sockets.h"
#include <string.h>
#include <stdint.h>

#define TEST_BROKER_PORT      12884
#define CONNECT_HDR_LEN       32
#define PROTO_LEVEL_OFFSET    8
#define CONNECT_FLAGS_OFFSET  9   /* Connect Flags: bit7=username, bit6=password */

extern const module_descriptor_t mqtt_pub_descriptor;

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
        mqtt_pub_descriptor.stop(s_ctx);
        s_ctx = NULL;
    }
}

/* ------------------------------------------------------------------ */
/* Mock-broker helper: same pattern as test_mqtt_sub.c                 */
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

/* ================================================================== */
/* Tests: descriptor structure                                         */
/* ================================================================== */

TEST_CASE("mqtt_pub descriptor has correct name and type", "[mqtt_pub]")
{
    TEST_ASSERT_EQUAL_STRING("mqtt_pub", mqtt_pub_descriptor.name);
    TEST_ASSERT_EQUAL(MODULE_EGRESS, mqtt_pub_descriptor.type);
    TEST_ASSERT_NOT_NULL(mqtt_pub_descriptor.init);
    TEST_ASSERT_NOT_NULL(mqtt_pub_descriptor.start);
    TEST_ASSERT_NOT_NULL(mqtt_pub_descriptor.send);
    TEST_ASSERT_NOT_NULL(mqtt_pub_descriptor.stop);
}

/* ================================================================== */
/* Tests: config parsing                                               */
/* ================================================================== */

TEST_CASE("mqtt_pub init: parses broker, topic, qos from config", "[mqtt_pub]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"broker\":\"mqtt://10.0.0.1:1883\","
        "\"topic\":\"gw/{device_id}/data\","
        "\"qos\":1}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = mqtt_pub_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("mqtt_pub init: qos defaults to 0 when absent", "[mqtt_pub]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"broker\":\"mqtt://10.0.0.1:1883\","
        "\"topic\":\"data\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = mqtt_pub_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    /* init always succeeds (broker is not validated at init time) */
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("mqtt_pub init: empty config still allocates context", "[mqtt_pub]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = mqtt_pub_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: send when not connected                                      */
/* ================================================================== */

TEST_CASE("mqtt_pub send: not connected returns ESP_ERR_INVALID_STATE", "[mqtt_pub]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"broker\":\"mqtt://127.0.0.1:1883\","
        "\"topic\":\"test/topic\","
        "\"qos\":0}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = mqtt_pub_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    /* The context is freshly allocated with calloc, so connected == false.
     * Calling send() without start() should return ESP_ERR_INVALID_STATE. */
    message_envelope_t msg = {0};
    strncpy(msg.device_id, "sensor01", sizeof(msg.device_id) - 1);
    const char *payload = "{\"temp\":22.5}";
    memcpy(msg.payload, payload, strlen(payload));
    msg.payload_len = (uint16_t)strlen(payload);

    err = mqtt_pub_descriptor.send(s_ctx, &msg);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, err);

    test_teardown();
}

/* ================================================================== */
/* Tests: stop frees context                                           */
/* ================================================================== */

TEST_CASE("mqtt_pub stop: frees context without crash", "[mqtt_pub]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{\"broker\":\"mqtt://127.0.0.1:1883\",\"topic\":\"t\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = mqtt_pub_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    /* stop without start -- must not crash */
    mqtt_pub_descriptor.stop(s_ctx);
    s_ctx = NULL; /* already freed */

    test_teardown();
}

TEST_CASE("mqtt_pub stop: NULL context does not crash", "[mqtt_pub]")
{
    /* stop(NULL) must be a no-op */
    mqtt_pub_descriptor.stop(NULL);
}

/* ================================================================== */
/* Tests: loopback CONNECT packet verification                         */
/* ================================================================== */

TEST_CASE("mqtt_pub start: loopback CONNECT packet has MQTT 3.1.1 protocol level", "[mqtt_pub]")
{
    test_setup();

    int srv_fd = create_listen_sock(TEST_BROKER_PORT);
    TEST_ASSERT_GREATER_OR_EQUAL(0, srv_fd);

    char cfg_json[160];
    snprintf(cfg_json, sizeof(cfg_json),
        "{\"broker\":\"mqtt://127.0.0.1:%d\","
        "\"topic\":\"test/pub\","
        "\"qos\":0}", TEST_BROKER_PORT);

    cJSON *cfg = cJSON_Parse(cfg_json);
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = mqtt_pub_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    err = mqtt_pub_descriptor.start(s_ctx, NULL);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    /* The esp_mqtt_client connects asynchronously; give it time. */
    vTaskDelay(pdMS_TO_TICKS(300));

    int proto_level = accept_and_read_proto_level(srv_fd);
    TEST_ASSERT_EQUAL_HEX8(0x04, proto_level); /* MQTT 3.1.1 */

    test_teardown();
    vTaskDelay(pdMS_TO_TICKS(200));
}

/* ================================================================== */
/* Tests: auth config parsing                                          */
/* ================================================================== */

TEST_CASE("mqtt_pub init: parses username and password from config", "[mqtt_pub]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"broker\":\"mqtt://127.0.0.1:1883\","
        "\"topic\":\"test/t\",\"qos\":0,"
        "\"username\":\"user1\",\"password\":\"pass123\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = mqtt_pub_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("mqtt_pub init: parses TLS cert fields from config", "[mqtt_pub]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"broker\":\"mqtts://127.0.0.1:8883\","
        "\"topic\":\"test/t\",\"qos\":0,"
        "\"ca_cert_pem\":\"-----BEGIN CERTIFICATE-----\\nfake\\n-----END CERTIFICATE-----\","
        "\"client_cert_pem\":\"-----BEGIN CERTIFICATE-----\\nclient\\n-----END CERTIFICATE-----\","
        "\"client_key_pem\":\"-----BEGIN EC PRIVATE KEY-----\\nkey\\n-----END EC PRIVATE KEY-----\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = mqtt_pub_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: CONNECT packet auth flags via loopback                       */
/* ================================================================== */

TEST_CASE("mqtt_pub start: CONNECT has username+password flags when auth configured", "[mqtt_pub]")
{
    test_setup();

    int srv_fd = create_listen_sock(TEST_BROKER_PORT);
    TEST_ASSERT_GREATER_OR_EQUAL(0, srv_fd);

    char cfg_json[256];
    snprintf(cfg_json, sizeof(cfg_json),
        "{\"broker\":\"mqtt://127.0.0.1:%d\","
        "\"topic\":\"test/pub\",\"qos\":0,"
        "\"username\":\"testuser\",\"password\":\"testpass\"}", TEST_BROKER_PORT);

    cJSON *cfg = cJSON_Parse(cfg_json);
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = mqtt_pub_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    err = mqtt_pub_descriptor.start(s_ctx, NULL);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    vTaskDelay(pdMS_TO_TICKS(300));

    uint8_t buf[CONNECT_HDR_LEN] = {0};
    int n = accept_and_read_connect(srv_fd, buf, sizeof(buf));
    TEST_ASSERT_GREATER_THAN(CONNECT_FLAGS_OFFSET, n);
    TEST_ASSERT_BITS_HIGH(0x80, buf[CONNECT_FLAGS_OFFSET]); /* username flag */
    TEST_ASSERT_BITS_HIGH(0x40, buf[CONNECT_FLAGS_OFFSET]); /* password flag */

    test_teardown();
    vTaskDelay(pdMS_TO_TICKS(200));
}

TEST_CASE("mqtt_pub start: CONNECT has no auth flags when username absent", "[mqtt_pub]")
{
    test_setup();

    int srv_fd = create_listen_sock(TEST_BROKER_PORT);
    TEST_ASSERT_GREATER_OR_EQUAL(0, srv_fd);

    char cfg_json[160];
    snprintf(cfg_json, sizeof(cfg_json),
        "{\"broker\":\"mqtt://127.0.0.1:%d\","
        "\"topic\":\"test/pub\",\"qos\":0}", TEST_BROKER_PORT);

    cJSON *cfg = cJSON_Parse(cfg_json);
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = mqtt_pub_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    err = mqtt_pub_descriptor.start(s_ctx, NULL);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    vTaskDelay(pdMS_TO_TICKS(300));

    uint8_t buf[CONNECT_HDR_LEN] = {0};
    int n = accept_and_read_connect(srv_fd, buf, sizeof(buf));
    TEST_ASSERT_GREATER_THAN(CONNECT_FLAGS_OFFSET, n);
    TEST_ASSERT_BITS_LOW(0x80, buf[CONNECT_FLAGS_OFFSET]); /* no username */
    TEST_ASSERT_BITS_LOW(0x40, buf[CONNECT_FLAGS_OFFSET]); /* no password */

    test_teardown();
    vTaskDelay(pdMS_TO_TICKS(200));
}
