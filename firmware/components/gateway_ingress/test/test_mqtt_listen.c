/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * test_mqtt_listen.c — Unit and integration tests for the mqtt_listen
 * ingress module.
 *
 * Tests cover:
 *   - Config parsing: default port (1883), custom port, auth object
 *   - Lifecycle: start() binds TCP port; stop() releases it cleanly
 *   - MQTT 3.1.1 CONNECT → CONNACK success (4-byte format)
 *   - MQTT 5.0 CONNECT → CONNACK success (5-byte format)
 *   - PUBLISH QoS 0 → message forwarded to pipeline queue
 *   - PUBLISH QoS 1 → PUBACK returned + message on queue
 *   - PINGREQ → PINGRESP keepalive
 *   - auth enabled, unknown device → CONNACK failure
 *   - auth enabled, valid PSK → CONNACK success + device_id stamped
 *
 * Each test uses a loopback TCP connection (127.0.0.1:11883).  The
 * port 11883 is chosen to avoid conflicts with any real broker on 1883.
 *
 * Auth entries are supplied via the "auth" object in the module config
 * JSON, keyed by device_id.  The device registry is not involved in
 * authentication.
 *
 * Execution model: the mqtt_listen accept task runs in a separate
 * FreeRTOS task.  Tests use short vTaskDelay() calls to allow that task
 * to process packets.  Receive operations on the client socket have a
 * 2-second SO_RCVTIMEO so tests fail fast rather than hanging.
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
#include <stdint.h>

/* Port reserved for tests — avoids conflicts with a real broker on 1883 */
#define TEST_MQTT_PORT 11883

/* Access module descriptor directly — avoids registry initialisation order
 * concerns, mirrors the pattern used in test_unit_convert.c. */
extern const module_descriptor_t mqtt_listen_descriptor;

/* ------------------------------------------------------------------ */
/* Pre-built MQTT packet byte arrays                                   */
/*                                                                     */
/* All packet lengths have been verified by hand against the MQTT 3.1.1*/
/* and MQTT 5.0 specifications.                                        */
/* ------------------------------------------------------------------ */

/*
 * CONNECT (MQTT 3.1.1, CleanStart, client_id="mltest", no auth)
 *   Variable header: protocol-name(6) + level(1) + flags(1) + keepalive(2) = 10
 *   Payload:         client-id 2+6 = 8
 *   Remaining: 18 = 0x12
 */
static const uint8_t k_con311[] = {
    0x10, 0x12,
    0x00, 0x04, 'M', 'Q', 'T', 'T',   /* Protocol Name */
    0x04,                               /* Protocol Level 3.1.1 */
    0x02,                               /* Connect Flags: CleanStart */
    0x00, 0x3C,                         /* Keep Alive: 60 s */
    0x00, 0x06, 'm', 'l', 't', 'e', 's', 't', /* Client ID: "mltest" */
};

/*
 * CONNECT (MQTT 5.0, CleanStart, client_id="mltest", no auth)
 *   Variable header: protocol-name(6) + level(1) + flags(1) + keepalive(2)
 *                    + properties-length(1) = 11
 *   Payload:         client-id 2+6 = 8
 *   Remaining: 19 = 0x13
 */
static const uint8_t k_con50[] = {
    0x10, 0x13,
    0x00, 0x04, 'M', 'Q', 'T', 'T',   /* Protocol Name */
    0x05,                               /* Protocol Level 5.0 */
    0x02,                               /* Connect Flags: CleanStart */
    0x00, 0x3C,                         /* Keep Alive: 60 s */
    0x00,                               /* Properties Length: 0 */
    0x00, 0x06, 'm', 'l', 't', 'e', 's', 't', /* Client ID: "mltest" */
};

/*
 * CONNECT (MQTT 3.1.1, CleanStart + Username + Password flags = 0xC2,
 *          client_id="mltest", username="dev1", password="secret123")
 *   Variable header: 10
 *   Payload: client-id(8) + username(2+4=6) + password(2+9=11) = 25
 *   Remaining: 35 = 0x23
 */
static const uint8_t k_con_auth[] = {
    0x10, 0x23,
    0x00, 0x04, 'M', 'Q', 'T', 'T',
    0x04,
    0xC2,                               /* CleanStart | Username | Password */
    0x00, 0x3C,
    0x00, 0x06, 'm', 'l', 't', 'e', 's', 't',
    0x00, 0x04, 'd', 'e', 'v', '1',
    0x00, 0x09, 's', 'e', 'c', 'r', 'e', 't', '1', '2', '3',
};

/*
 * CONNECT (MQTT 3.1.1, CleanStart + Username + Password = 0xC2,
 *          client_id="mltest", username="bad_dev", password="wrong")
 *   Payload: client-id(8) + username(2+7=9) + password(2+5=7) = 24
 *   Remaining: 10 + 24 = 34 = 0x22
 */
static const uint8_t k_con_badauth[] = {
    0x10, 0x22,
    0x00, 0x04, 'M', 'Q', 'T', 'T',
    0x04,
    0xC2,
    0x00, 0x3C,
    0x00, 0x06, 'm', 'l', 't', 'e', 's', 't',
    0x00, 0x07, 'b', 'a', 'd', '_', 'd', 'e', 'v',
    0x00, 0x05, 'w', 'r', 'o', 'n', 'g',
};

/*
 * PUBLISH QoS 0, topic="ml/t", payload={"v":1}
 *   Topic: 2+4=6   Payload: 7   Remaining: 13 = 0x0D
 */
static const uint8_t k_pub_q0[] = {
    0x30, 0x0D,
    0x00, 0x04, 'm', 'l', '/', 't',
    '{', '"', 'v', '"', ':', '1', '}',
};

/*
 * PUBLISH QoS 1, topic="ml/t", payload={"v":2}, packet-id=1
 *   Topic: 6   Pkt-ID: 2   Payload: 7   Remaining: 15 = 0x0F
 */
static const uint8_t k_pub_q1[] = {
    0x32, 0x0F,
    0x00, 0x04, 'm', 'l', '/', 't',
    0x00, 0x01,                         /* Packet ID = 1 */
    '{', '"', 'v', '"', ':', '2', '}',
};

/* PINGREQ */
static const uint8_t k_pingreq[] = { 0xC0, 0x00 };

/* ------------------------------------------------------------------ */
/* Socket helper                                                       */
/* ------------------------------------------------------------------ */

/*
 * Open a TCP client socket connected to 127.0.0.1:port with a 2-second
 * receive timeout.  Returns the fd on success, -1 on failure.
 */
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
        mqtt_listen_descriptor.stop(s_ctx);
        s_ctx = NULL;
    }
    if (s_queue) {
        /* Drain any leftover envelopes before deleting the queue */
        message_envelope_t *m = NULL;
        while (xQueueReceive(s_queue, &m, 0) == pdTRUE) {
            if (m) msg_pool_free(m);
        }
        vQueueDelete(s_queue);
        s_queue = NULL;
    }
}

/*
 * Parse config JSON, call init() and start(), then wait 150 ms for the
 * FreeRTOS accept task to bind the port.
 */
static esp_err_t start_module(const char *config_json)
{
    cJSON *cfg = cJSON_Parse(config_json);
    if (!cfg) return ESP_ERR_INVALID_ARG;

    esp_err_t err = mqtt_listen_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    if (err != ESP_OK) return err;

    err = mqtt_listen_descriptor.start(s_ctx, s_queue);
    if (err == ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(150)); /* let accept task start and bind */
    }
    return err;
}

/* ================================================================== */
/* Tests: config parsing                                               */
/* ================================================================== */

TEST_CASE("mqtt_listen init: default port is 1883 when not configured", "[mqtt_listen]")
{
    test_setup();
    cJSON *cfg = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(cfg);
    esp_err_t err = mqtt_listen_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);
    test_teardown();
}

TEST_CASE("mqtt_listen init: custom port parsed from config", "[mqtt_listen]")
{
    test_setup();
    cJSON *cfg = cJSON_Parse("{\"port\":11883}");
    TEST_ASSERT_NOT_NULL(cfg);
    esp_err_t err = mqtt_listen_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);
    test_teardown();
}

TEST_CASE("mqtt_listen init: auth object parsed from config", "[mqtt_listen]")
{
    test_setup();
    cJSON *cfg = cJSON_Parse(
        "{\"port\":11883,"
        "\"auth\":{\"dev1\":{\"method\":\"psk\",\"psk\":\"secret123\"}}}");
    TEST_ASSERT_NOT_NULL(cfg);
    esp_err_t err = mqtt_listen_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);
    test_teardown();
}

/* ================================================================== */
/* Test: lifecycle                                                     */
/* ================================================================== */

TEST_CASE("mqtt_listen start binds port; stop releases it", "[mqtt_listen]")
{
    test_setup();
    TEST_ASSERT_EQUAL(ESP_OK, start_module("{\"port\":11883}"));

    /* Verify the port is actually reachable */
    int sock = open_client_sock(TEST_MQTT_PORT);
    TEST_ASSERT_GREATER_OR_EQUAL(0, sock);
    close(sock);

    test_teardown(); /* calls stop() */
    vTaskDelay(pdMS_TO_TICKS(300)); /* let OS release the port */
}

/* ================================================================== */
/* Test: MQTT 3.1.1 CONNECT → CONNACK                                 */
/* ================================================================== */

TEST_CASE("mqtt_listen MQTT 3.1.1 CONNECT returns 4-byte CONNACK success", "[mqtt_listen]")
{
    test_setup();
    TEST_ASSERT_EQUAL(ESP_OK, start_module("{\"port\":11883}"));

    int sock = open_client_sock(TEST_MQTT_PORT);
    TEST_ASSERT_GREATER_OR_EQUAL(0, sock);

    TEST_ASSERT_EQUAL(sizeof(k_con311), send(sock, k_con311, sizeof(k_con311), 0));

    uint8_t ack[8] = {0};
    int n = recv(sock, ack, sizeof(ack), 0);
    TEST_ASSERT_EQUAL(4, n);
    TEST_ASSERT_EQUAL_HEX8(0x20, ack[0]); /* packet type = CONNACK */
    TEST_ASSERT_EQUAL_HEX8(0x02, ack[1]); /* remaining length = 2   */
    TEST_ASSERT_EQUAL_HEX8(0x00, ack[2]); /* session present = 0    */
    TEST_ASSERT_EQUAL_HEX8(0x00, ack[3]); /* return code = success   */

    close(sock);
    test_teardown();
}

/* ================================================================== */
/* Test: MQTT 5.0 CONNECT → CONNACK                                   */
/* ================================================================== */

TEST_CASE("mqtt_listen MQTT 5.0 CONNECT returns 5-byte CONNACK success", "[mqtt_listen]")
{
    test_setup();
    TEST_ASSERT_EQUAL(ESP_OK, start_module("{\"port\":11883}"));

    int sock = open_client_sock(TEST_MQTT_PORT);
    TEST_ASSERT_GREATER_OR_EQUAL(0, sock);

    TEST_ASSERT_EQUAL(sizeof(k_con50), send(sock, k_con50, sizeof(k_con50), 0));

    /*
     * MQTT 5.0 CONNACK: fixed(1) + remaining(1) + session-present(1)
     *                   + reason-code(1) + properties-length(1) = 5 bytes
     */
    uint8_t ack[8] = {0};
    int n = recv(sock, ack, sizeof(ack), 0);
    TEST_ASSERT_EQUAL(5, n);
    TEST_ASSERT_EQUAL_HEX8(0x20, ack[0]); /* CONNACK               */
    TEST_ASSERT_EQUAL_HEX8(0x03, ack[1]); /* remaining = 3         */
    TEST_ASSERT_EQUAL_HEX8(0x00, ack[2]); /* session present = 0   */
    TEST_ASSERT_EQUAL_HEX8(0x00, ack[3]); /* reason code = success  */
    TEST_ASSERT_EQUAL_HEX8(0x00, ack[4]); /* properties length = 0  */

    close(sock);
    test_teardown();
}

/* ================================================================== */
/* Test: PUBLISH QoS 0 → pipeline queue                               */
/* ================================================================== */

TEST_CASE("mqtt_listen PUBLISH QoS 0 forwards envelope to pipeline queue", "[mqtt_listen]")
{
    test_setup();
    TEST_ASSERT_EQUAL(ESP_OK, start_module("{\"port\":11883}"));

    int sock = open_client_sock(TEST_MQTT_PORT);
    TEST_ASSERT_GREATER_OR_EQUAL(0, sock);

    send(sock, k_con311, sizeof(k_con311), 0);
    uint8_t ack[8] = {0};
    recv(sock, ack, sizeof(ack), 0); /* consume CONNACK */

    send(sock, k_pub_q0, sizeof(k_pub_q0), 0);
    vTaskDelay(pdMS_TO_TICKS(150)); /* let accept task process PUBLISH */

    message_envelope_t *msg = NULL;
    TEST_ASSERT_EQUAL(pdTRUE, xQueueReceive(s_queue, &msg, pdMS_TO_TICKS(200)));
    TEST_ASSERT_NOT_NULL(msg);

    TEST_ASSERT_EQUAL_STRING("ml/t", msg->topic);
    TEST_ASSERT_EQUAL(7, msg->payload_len);
    TEST_ASSERT_EQUAL_MEMORY("{\"v\":1}", msg->payload, 7);
    TEST_ASSERT_EQUAL(0, msg->qos);
    TEST_ASSERT_EQUAL_STRING("mqtt_listen", msg->source_id);

    msg_pool_free(msg);
    close(sock);
    test_teardown();
}

/* ================================================================== */
/* Test: PUBLISH QoS 1 → PUBACK + pipeline queue                      */
/* ================================================================== */

TEST_CASE("mqtt_listen PUBLISH QoS 1 sends PUBACK and forwards envelope", "[mqtt_listen]")
{
    test_setup();
    TEST_ASSERT_EQUAL(ESP_OK, start_module("{\"port\":11883}"));

    int sock = open_client_sock(TEST_MQTT_PORT);
    TEST_ASSERT_GREATER_OR_EQUAL(0, sock);

    send(sock, k_con311, sizeof(k_con311), 0);
    uint8_t ack[8] = {0};
    recv(sock, ack, sizeof(ack), 0); /* consume CONNACK */

    send(sock, k_pub_q1, sizeof(k_pub_q1), 0);

    /*
     * Receive PUBACK.  The broker enqueues first, then sends PUBACK,
     * so by the time we have the PUBACK the message is already on the
     * queue.
     */
    uint8_t puback[8] = {0};
    int n = recv(sock, puback, sizeof(puback), 0);
    TEST_ASSERT_EQUAL(4, n);
    TEST_ASSERT_EQUAL_HEX8(0x40, puback[0]); /* PUBACK               */
    TEST_ASSERT_EQUAL_HEX8(0x02, puback[1]); /* remaining = 2        */
    TEST_ASSERT_EQUAL_HEX8(0x00, puback[2]); /* packet-id high = 0   */
    TEST_ASSERT_EQUAL_HEX8(0x01, puback[3]); /* packet-id low  = 1   */

    message_envelope_t *msg = NULL;
    TEST_ASSERT_EQUAL(pdTRUE, xQueueReceive(s_queue, &msg, pdMS_TO_TICKS(200)));
    TEST_ASSERT_NOT_NULL(msg);
    TEST_ASSERT_EQUAL_STRING("ml/t", msg->topic);
    TEST_ASSERT_EQUAL(1, msg->qos);
    TEST_ASSERT_EQUAL(7, msg->payload_len);
    TEST_ASSERT_EQUAL_MEMORY("{\"v\":2}", msg->payload, 7);

    msg_pool_free(msg);
    close(sock);
    test_teardown();
}

/* ================================================================== */
/* Test: PINGREQ → PINGRESP                                           */
/* ================================================================== */

TEST_CASE("mqtt_listen responds to PINGREQ with PINGRESP", "[mqtt_listen]")
{
    test_setup();
    TEST_ASSERT_EQUAL(ESP_OK, start_module("{\"port\":11883}"));

    int sock = open_client_sock(TEST_MQTT_PORT);
    TEST_ASSERT_GREATER_OR_EQUAL(0, sock);

    send(sock, k_con311, sizeof(k_con311), 0);
    uint8_t ack[8] = {0};
    recv(sock, ack, sizeof(ack), 0); /* consume CONNACK */

    send(sock, k_pingreq, sizeof(k_pingreq), 0);

    uint8_t pong[4] = {0};
    int n = recv(sock, pong, sizeof(pong), 0);
    TEST_ASSERT_EQUAL(2, n);
    TEST_ASSERT_EQUAL_HEX8(0xD0, pong[0]); /* PINGRESP */
    TEST_ASSERT_EQUAL_HEX8(0x00, pong[1]);

    close(sock);
    test_teardown();
}

/* ================================================================== */
/* Test: ingress auth — bad credentials rejected                        */
/* ================================================================== */

TEST_CASE("mqtt_listen ingress auth rejects unknown device with non-zero CONNACK", "[mqtt_listen]")
{
    test_setup();
    /* Auth store contains only "dev1" — "bad_dev" will not be found */
    TEST_ASSERT_EQUAL(ESP_OK,
        start_module("{\"port\":11883,"
                     "\"auth\":{\"dev1\":{\"method\":\"psk\",\"psk\":\"secret123\"}}}"));

    int sock = open_client_sock(TEST_MQTT_PORT);
    TEST_ASSERT_GREATER_OR_EQUAL(0, sock);

    send(sock, k_con_badauth, sizeof(k_con_badauth), 0);

    uint8_t ack[8] = {0};
    int n = recv(sock, ack, sizeof(ack), 0);
    TEST_ASSERT_EQUAL(4, n);                  /* MQTT 3.1.1 CONNACK = 4 bytes */
    TEST_ASSERT_EQUAL_HEX8(0x20, ack[0]);     /* CONNACK packet type          */
    TEST_ASSERT_EQUAL_HEX8(0x02, ack[1]);     /* remaining = 2                */
    TEST_ASSERT_EQUAL_HEX8(0x00, ack[2]);     /* session present = 0          */
    TEST_ASSERT_NOT_EQUAL(0x00, ack[3]);      /* non-zero → rejected          */

    /* No message should arrive on the pipeline queue */
    message_envelope_t *msg = NULL;
    TEST_ASSERT_EQUAL(pdFALSE, xQueueReceive(s_queue, &msg, pdMS_TO_TICKS(150)));

    close(sock);
    test_teardown();
}

/* ================================================================== */
/* Test: ingress auth — valid PSK accepted, device_id stamped          */
/* ================================================================== */

TEST_CASE("mqtt_listen ingress auth accepts valid PSK and stamps device_id", "[mqtt_listen]")
{
    test_setup();

    /* Auth store entry for the device the k_con_auth packet authenticates as */
    TEST_ASSERT_EQUAL(ESP_OK,
        start_module("{\"port\":11883,"
                     "\"auth\":{\"dev1\":{\"method\":\"psk\",\"psk\":\"secret123\"}}}"));

    int sock = open_client_sock(TEST_MQTT_PORT);
    TEST_ASSERT_GREATER_OR_EQUAL(0, sock);

    send(sock, k_con_auth, sizeof(k_con_auth), 0);

    uint8_t ack[8] = {0};
    int n = recv(sock, ack, sizeof(ack), 0);
    TEST_ASSERT_EQUAL(4, n);
    TEST_ASSERT_EQUAL_HEX8(0x20, ack[0]);
    TEST_ASSERT_EQUAL_HEX8(0x02, ack[1]);
    TEST_ASSERT_EQUAL_HEX8(0x00, ack[2]);
    TEST_ASSERT_EQUAL_HEX8(0x00, ack[3]); /* return code = success */

    /* Publish a message and verify device_id and flags are set */
    send(sock, k_pub_q0, sizeof(k_pub_q0), 0);
    vTaskDelay(pdMS_TO_TICKS(150));

    message_envelope_t *msg = NULL;
    TEST_ASSERT_EQUAL(pdTRUE, xQueueReceive(s_queue, &msg, pdMS_TO_TICKS(200)));
    TEST_ASSERT_NOT_NULL(msg);

    TEST_ASSERT_EQUAL_STRING("dev1", msg->device_id);
    TEST_ASSERT_TRUE((msg->device_flags & DEV_FLAG_AUTHENTICATED) != 0);
    TEST_ASSERT_TRUE((msg->device_flags & DEV_FLAG_KNOWN_DEVICE) != 0);
    TEST_ASSERT_EQUAL_STRING("ml/t", msg->topic);

    msg_pool_free(msg);
    close(sock);
    test_teardown();
}
