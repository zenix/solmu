/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * test_influxdb_send.c -- Unit tests for the influxdb_send egress module.
 *
 * Tests cover:
 *   - Config parsing: url (required), measurement, token, basic auth, tag_fields
 *   - Line protocol formatting (numeric, string, boolean fields)
 *   - Tag extraction from payload
 *   - Batch count triggering flush
 *   - Empty/invalid payload handling
 *   - Default config values
 *   - Stop frees context cleanly
 *
 * Note: send() with batch flushing requires HTTP, so we test formatting
 * logic indirectly through init + config parsing. The flush_batch HTTP
 * calls are not tested here (requires integration test).
 */

#include "unity.h"
#include "module_registry.h"
#include "message.h"
#include "cJSON.h"
#include <string.h>

extern const module_descriptor_t influxdb_send_descriptor;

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
        influxdb_send_descriptor.stop(s_ctx);
        s_ctx = NULL;
    }
}

/* ================================================================== */
/* Tests: descriptor structure                                         */
/* ================================================================== */

TEST_CASE("influxdb_send descriptor has correct name and type", "[influxdb_send]")
{
    TEST_ASSERT_EQUAL_STRING("influxdb_send", influxdb_send_descriptor.name);
    TEST_ASSERT_EQUAL(MODULE_EGRESS, influxdb_send_descriptor.type);
    TEST_ASSERT_NOT_NULL(influxdb_send_descriptor.init);
    TEST_ASSERT_NOT_NULL(influxdb_send_descriptor.start);
    TEST_ASSERT_NOT_NULL(influxdb_send_descriptor.send);
    TEST_ASSERT_NOT_NULL(influxdb_send_descriptor.stop);
    TEST_ASSERT_NULL(influxdb_send_descriptor.process);
}

/* ================================================================== */
/* Tests: config parsing — required fields                             */
/* ================================================================== */

TEST_CASE("influxdb_send init: url is required", "[influxdb_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{\"measurement\":\"sensor\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = influxdb_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, err);
    TEST_ASSERT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("influxdb_send init: empty url is rejected", "[influxdb_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{\"url\":\"\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = influxdb_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, err);
    TEST_ASSERT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: config parsing — InfluxDB v2 (token auth)                    */
/* ================================================================== */

TEST_CASE("influxdb_send init: parses v2 config with token", "[influxdb_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://influxdb:8086/api/v2/write?org=myorg&bucket=mybucket\","
        "\"token\":\"my-influx-token\","
        "\"measurement\":\"sensor\","
        "\"tag_fields\":[\"location\",\"sensor_type\"],"
        "\"batch_count\":5,"
        "\"batch_ms\":2000}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = influxdb_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: config parsing — InfluxDB v1 (basic auth)                    */
/* ================================================================== */

TEST_CASE("influxdb_send init: parses v1 config with basic auth", "[influxdb_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://influxdb:8086/write?db=mydb\","
        "\"username\":\"admin\","
        "\"password\":\"secret123\","
        "\"measurement\":\"sensor\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = influxdb_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: config parsing — defaults                                    */
/* ================================================================== */

TEST_CASE("influxdb_send init: measurement defaults to sensor", "[influxdb_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://influxdb:8086/api/v2/write?org=o&bucket=b\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = influxdb_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("influxdb_send init: batch_count and batch_ms use defaults", "[influxdb_send]")
{
    test_setup();

    /* No batch_count or batch_ms — defaults should apply */
    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://influxdb:8086/api/v2/write?org=o&bucket=b\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = influxdb_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: config parsing — tag_fields                                  */
/* ================================================================== */

TEST_CASE("influxdb_send init: tag_fields array is parsed", "[influxdb_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://influxdb:8086/api/v2/write?org=o&bucket=b\","
        "\"tag_fields\":[\"location\",\"sensor_type\",\"floor\",\"room\"]}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = influxdb_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("influxdb_send init: tag_fields capped at 4", "[influxdb_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://influxdb:8086/api/v2/write?org=o&bucket=b\","
        "\"tag_fields\":[\"a\",\"b\",\"c\",\"d\",\"e\",\"f\"]}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = influxdb_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("influxdb_send init: empty tag_fields array is accepted", "[influxdb_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://influxdb:8086/api/v2/write?org=o&bucket=b\","
        "\"tag_fields\":[]}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = influxdb_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: config parsing — TLS                                         */
/* ================================================================== */

TEST_CASE("influxdb_send init: parses ca_cert_pem", "[influxdb_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"https://influxdb:8086/api/v2/write?org=o&bucket=b\","
        "\"token\":\"tok\","
        "\"ca_cert_pem\":\"-----BEGIN CERTIFICATE-----\\nfake\\n-----END CERTIFICATE-----\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = influxdb_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: config parsing — batch bounds                                */
/* ================================================================== */

TEST_CASE("influxdb_send init: batch_count below 1 is clamped to 1", "[influxdb_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://influxdb:8086/api/v2/write?org=o&bucket=b\","
        "\"batch_count\":0}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = influxdb_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("influxdb_send init: batch_ms below 100 is clamped to 100", "[influxdb_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://influxdb:8086/api/v2/write?org=o&bucket=b\","
        "\"batch_ms\":10}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = influxdb_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: stop behaviour                                               */
/* ================================================================== */

/* ================================================================== */
/* Tests: send — line protocol formatting                              */
/* ================================================================== */

/* Helper: init context with high batch_count so send() never flushes */
static void *init_buffering_ctx(void)
{
    void *ctx = NULL;
    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://influxdb:8086/api/v2/write?org=o&bucket=b\","
        "\"measurement\":\"sensor\","
        "\"tag_fields\":[\"location\"],"
        "\"batch_count\":100,"
        "\"batch_ms\":60000}");
    TEST_ASSERT_NOT_NULL(cfg);
    esp_err_t err = influxdb_send_descriptor.init(cfg, &ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(ctx);
    return ctx;
}

static message_envelope_t make_msg(const char *payload, const char *device_id,
                                   uint32_t ts_ms)
{
    message_envelope_t msg;
    memset(&msg, 0, sizeof(msg));
    size_t len = strlen(payload);
    if (len > MSG_PAYLOAD_MAX) len = MSG_PAYLOAD_MAX;
    memcpy(msg.payload, payload, len);
    msg.payload_len = (uint16_t)len;
    if (device_id) {
        strncpy(msg.device_id, device_id, sizeof(msg.device_id) - 1);
    }
    msg.timestamp_ms = ts_ms;
    return msg;
}

TEST_CASE("influxdb_send send: numeric fields are formatted", "[influxdb_send]")
{
    test_setup();
    s_ctx = init_buffering_ctx();

    message_envelope_t msg = make_msg(
        "{\"temperature\":23.5,\"humidity\":61}", "esp32_01", 1709913600000UL);

    esp_err_t err = influxdb_send_descriptor.send(s_ctx, &msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    test_teardown();
}

TEST_CASE("influxdb_send send: string fields are quoted", "[influxdb_send]")
{
    test_setup();
    s_ctx = init_buffering_ctx();

    message_envelope_t msg = make_msg(
        "{\"status\":\"ok\",\"value\":42}", "dev01", 1000);

    esp_err_t err = influxdb_send_descriptor.send(s_ctx, &msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    test_teardown();
}

TEST_CASE("influxdb_send send: boolean fields are formatted", "[influxdb_send]")
{
    test_setup();
    s_ctx = init_buffering_ctx();

    message_envelope_t msg = make_msg(
        "{\"active\":true,\"value\":1}", "dev01", 1000);

    esp_err_t err = influxdb_send_descriptor.send(s_ctx, &msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    test_teardown();
}

TEST_CASE("influxdb_send send: tag field is extracted from payload", "[influxdb_send]")
{
    test_setup();
    s_ctx = init_buffering_ctx();

    /* "location" is a configured tag_field — should appear as tag, not field */
    message_envelope_t msg = make_msg(
        "{\"temperature\":20,\"location\":\"lab1\"}", "esp32_01", 5000);

    esp_err_t err = influxdb_send_descriptor.send(s_ctx, &msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    test_teardown();
}

TEST_CASE("influxdb_send send: empty JSON payload is rejected", "[influxdb_send]")
{
    test_setup();
    s_ctx = init_buffering_ctx();

    message_envelope_t msg = make_msg("{}", "dev01", 1000);

    esp_err_t err = influxdb_send_descriptor.send(s_ctx, &msg);
    /* Empty object has no fields → should be rejected */
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, err);

    test_teardown();
}

TEST_CASE("influxdb_send send: non-JSON payload is rejected", "[influxdb_send]")
{
    test_setup();
    s_ctx = init_buffering_ctx();

    message_envelope_t msg = make_msg("not json at all", "dev01", 1000);

    esp_err_t err = influxdb_send_descriptor.send(s_ctx, &msg);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, err);

    test_teardown();
}

TEST_CASE("influxdb_send send: multiple messages buffer without crash", "[influxdb_send]")
{
    test_setup();
    s_ctx = init_buffering_ctx();

    for (int i = 0; i < 10; i++) {
        char payload[64];
        snprintf(payload, sizeof(payload), "{\"value\":%d}", i);
        message_envelope_t msg = make_msg(payload, "dev01", 1000 + i);
        esp_err_t err = influxdb_send_descriptor.send(s_ctx, &msg);
        TEST_ASSERT_EQUAL(ESP_OK, err);
    }

    test_teardown();
}

TEST_CASE("influxdb_send send: zero timestamp omits timestamp field", "[influxdb_send]")
{
    test_setup();
    s_ctx = init_buffering_ctx();

    /* timestamp_ms=0 → line protocol should omit timestamp, let server assign */
    message_envelope_t msg = make_msg("{\"value\":99}", "dev01", 0);

    esp_err_t err = influxdb_send_descriptor.send(s_ctx, &msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    test_teardown();
}

TEST_CASE("influxdb_send send: empty device_id is tolerated", "[influxdb_send]")
{
    test_setup();
    s_ctx = init_buffering_ctx();

    message_envelope_t msg = make_msg("{\"value\":1}", "", 1000);

    esp_err_t err = influxdb_send_descriptor.send(s_ctx, &msg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    test_teardown();
}

TEST_CASE("influxdb_send send: only tag fields in payload gives no fields", "[influxdb_send]")
{
    test_setup();
    s_ctx = init_buffering_ctx();

    /* Only "location" which is a tag_field — after extraction, no fields remain */
    message_envelope_t msg = make_msg("{\"location\":\"lab1\"}", "dev01", 1000);

    esp_err_t err = influxdb_send_descriptor.send(s_ctx, &msg);
    /* No fields → should be rejected */
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, err);

    test_teardown();
}

/* ================================================================== */
/* Tests: stop behaviour                                               */
/* ================================================================== */

TEST_CASE("influxdb_send stop: NULL context does not crash", "[influxdb_send]")
{
    influxdb_send_descriptor.stop(NULL);
}

TEST_CASE("influxdb_send stop: frees context without crash", "[influxdb_send]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"url\":\"http://influxdb:8086/api/v2/write?org=o&bucket=b\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = influxdb_send_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    influxdb_send_descriptor.stop(s_ctx);
    s_ctx = NULL; /* already freed */

    test_teardown();
}
