/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * test_mtc_xml_parser.c — Unit tests for the MTConnect XML parser.
 *
 * Tests cover:
 *   - Single data item extraction (name, value, id, timestamp)
 *   - Multiple data items from one DeviceStream
 *   - nextSequence extraction from Header
 *   - data_items filter: accept listed, reject others
 *   - Empty data_items accepts all
 *   - mtc_device filter skips non-matching DeviceStream
 *   - Condition category handling
 *   - Chunked input (split across multiple feed() calls)
 *   - Long value truncation
 *   - UNAVAILABLE text content
 */

#include "unity.h"
#include "mtc_xml_parser.h"
#include <string.h>
#include <stdio.h>

/* ------------------------------------------------------------------ */
/* Helpers                                                              */
/* ------------------------------------------------------------------ */

#define MAX_CAPTURED 16

typedef struct {
    char elem_name[32];
    char data_item_id[32];
    char timestamp[32];
    char sub_type[32];
    char component[32];
    char category[16];
    char value[MTC_VALUE_BUF_LEN];
} captured_item_t;

static captured_item_t s_items[MAX_CAPTURED];
static int s_item_count;

static void capture_cb(const mtc_data_item_t *item, void *user_data)
{
    (void)user_data;
    if (s_item_count >= MAX_CAPTURED) return;
    captured_item_t *c = &s_items[s_item_count++];
    strncpy(c->elem_name, item->elem_name ? item->elem_name : "", sizeof(c->elem_name) - 1);
    strncpy(c->data_item_id, item->data_item_id ? item->data_item_id : "", sizeof(c->data_item_id) - 1);
    strncpy(c->timestamp, item->timestamp ? item->timestamp : "", sizeof(c->timestamp) - 1);
    strncpy(c->sub_type, item->sub_type ? item->sub_type : "", sizeof(c->sub_type) - 1);
    strncpy(c->component, item->component ? item->component : "", sizeof(c->component) - 1);
    strncpy(c->category, item->category ? item->category : "", sizeof(c->category) - 1);
    strncpy(c->value, item->value ? item->value : "", sizeof(c->value) - 1);
}

static void reset_captured(void)
{
    memset(s_items, 0, sizeof(s_items));
    s_item_count = 0;
}

/* Minimal MTConnect /current XML */
static const char *MINIMAL_CURRENT_XML =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
    "<MTConnectStreams>"
    "<Header nextSequence=\"42\" firstSequence=\"1\" lastSequence=\"41\"/>"
    "<Streams>"
    "<DeviceStream name=\"Haas-1\" uuid=\"abc\">"
    "<ComponentStream name=\"Rotary\" component=\"Rotary\" componentId=\"r1\">"
    "<Samples>"
    "<SpindleSpeed dataItemId=\"ss1\" timestamp=\"2024-01-01T00:00:00Z\" subType=\"ACTUAL\">12000</SpindleSpeed>"
    "</Samples>"
    "</ComponentStream>"
    "</DeviceStream>"
    "</Streams>"
    "</MTConnectStreams>";

/* Multi-item XML */
static const char *MULTI_ITEM_XML =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
    "<MTConnectStreams>"
    "<Header nextSequence=\"100\"/>"
    "<Streams>"
    "<DeviceStream name=\"Haas-1\">"
    "<ComponentStream name=\"Linear\" component=\"Linear\" componentId=\"x1\">"
    "<Samples>"
    "<Position dataItemId=\"p1\" timestamp=\"2024-01-01T00:00:01Z\">250.5</Position>"
    "<SpindleSpeed dataItemId=\"ss1\" timestamp=\"2024-01-01T00:00:01Z\">8000</SpindleSpeed>"
    "</Samples>"
    "<Events>"
    "<Execution dataItemId=\"e1\" timestamp=\"2024-01-01T00:00:01Z\">ACTIVE</Execution>"
    "</Events>"
    "</ComponentStream>"
    "</DeviceStream>"
    "</Streams>"
    "</MTConnectStreams>";

/* Condition XML */
static const char *CONDITION_XML =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
    "<MTConnectStreams>"
    "<Header nextSequence=\"50\"/>"
    "<Streams>"
    "<DeviceStream name=\"Haas-1\">"
    "<ComponentStream name=\"Controller\" component=\"Controller\" componentId=\"c1\">"
    "<Condition>"
    "<Normal dataItemId=\"cond1\" timestamp=\"2024-01-01T00:00:00Z\">all clear</Normal>"
    "<Warning dataItemId=\"cond2\" timestamp=\"2024-01-01T00:00:01Z\">overtemp</Warning>"
    "<Fault dataItemId=\"cond3\" timestamp=\"2024-01-01T00:00:02Z\">spindle jam</Fault>"
    "</Condition>"
    "</ComponentStream>"
    "</DeviceStream>"
    "</Streams>"
    "</MTConnectStreams>";

/* Two DeviceStreams */
static const char *TWO_DEVICE_XML =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
    "<MTConnectStreams>"
    "<Header nextSequence=\"200\"/>"
    "<Streams>"
    "<DeviceStream name=\"Machine-A\">"
    "<ComponentStream name=\"Spindle\">"
    "<Samples>"
    "<SpindleSpeed dataItemId=\"ssA\" timestamp=\"2024-01-01T00:00:00Z\">5000</SpindleSpeed>"
    "</Samples>"
    "</ComponentStream>"
    "</DeviceStream>"
    "<DeviceStream name=\"Machine-B\">"
    "<ComponentStream name=\"Spindle\">"
    "<Samples>"
    "<SpindleSpeed dataItemId=\"ssB\" timestamp=\"2024-01-01T00:00:00Z\">7000</SpindleSpeed>"
    "</Samples>"
    "</ComponentStream>"
    "</DeviceStream>"
    "</Streams>"
    "</MTConnectStreams>";

/* ------------------------------------------------------------------ */
/* Tests                                                                */
/* ------------------------------------------------------------------ */

TEST_CASE("mtc_parser: single SpindleSpeed from /current XML", "[mtc_xml_parser]")
{
    reset_captured();
    mtc_parse_state_t *ps = mtc_parser_create(NULL, NULL, 0, capture_cb, NULL);
    TEST_ASSERT_NOT_NULL(ps);

    mtc_parser_feed(ps, MINIMAL_CURRENT_XML, strlen(MINIMAL_CURRENT_XML));

    TEST_ASSERT_EQUAL(1, s_item_count);
    TEST_ASSERT_EQUAL_STRING("SpindleSpeed", s_items[0].elem_name);
    TEST_ASSERT_EQUAL_STRING("12000", s_items[0].value);
    TEST_ASSERT_EQUAL_STRING("ss1", s_items[0].data_item_id);
    TEST_ASSERT_EQUAL_STRING("2024-01-01T00:00:00Z", s_items[0].timestamp);
    TEST_ASSERT_EQUAL_STRING("ACTUAL", s_items[0].sub_type);
    TEST_ASSERT_EQUAL_STRING("Rotary", s_items[0].component);
    TEST_ASSERT_EQUAL_STRING("Samples", s_items[0].category);

    mtc_parser_destroy(ps);
}

TEST_CASE("mtc_parser: extracts nextSequence from Header", "[mtc_xml_parser]")
{
    reset_captured();
    mtc_parse_state_t *ps = mtc_parser_create(NULL, NULL, 0, capture_cb, NULL);
    TEST_ASSERT_NOT_NULL(ps);

    mtc_parser_feed(ps, MINIMAL_CURRENT_XML, strlen(MINIMAL_CURRENT_XML));

    TEST_ASSERT_EQUAL(42, mtc_parser_get_next_sequence(ps));

    mtc_parser_destroy(ps);
}

TEST_CASE("mtc_parser: multiple data items from one DeviceStream", "[mtc_xml_parser]")
{
    reset_captured();
    mtc_parse_state_t *ps = mtc_parser_create(NULL, NULL, 0, capture_cb, NULL);
    TEST_ASSERT_NOT_NULL(ps);

    mtc_parser_feed(ps, MULTI_ITEM_XML, strlen(MULTI_ITEM_XML));

    TEST_ASSERT_EQUAL(3, s_item_count);
    TEST_ASSERT_EQUAL_STRING("Position", s_items[0].elem_name);
    TEST_ASSERT_EQUAL_STRING("250.5", s_items[0].value);
    TEST_ASSERT_EQUAL_STRING("Samples", s_items[0].category);

    TEST_ASSERT_EQUAL_STRING("SpindleSpeed", s_items[1].elem_name);
    TEST_ASSERT_EQUAL_STRING("8000", s_items[1].value);

    TEST_ASSERT_EQUAL_STRING("Execution", s_items[2].elem_name);
    TEST_ASSERT_EQUAL_STRING("ACTIVE", s_items[2].value);
    TEST_ASSERT_EQUAL_STRING("Events", s_items[2].category);

    TEST_ASSERT_EQUAL(100, mtc_parser_get_next_sequence(ps));

    mtc_parser_destroy(ps);
}

TEST_CASE("mtc_parser: data_items filter accepts listed items only", "[mtc_xml_parser]")
{
    reset_captured();
    const char filter[][MTC_DATA_ITEM_NAME_LEN] = { "SpindleSpeed" };
    mtc_parse_state_t *ps = mtc_parser_create(NULL, filter, 1, capture_cb, NULL);
    TEST_ASSERT_NOT_NULL(ps);

    mtc_parser_feed(ps, MULTI_ITEM_XML, strlen(MULTI_ITEM_XML));

    TEST_ASSERT_EQUAL(1, s_item_count);
    TEST_ASSERT_EQUAL_STRING("SpindleSpeed", s_items[0].elem_name);
    TEST_ASSERT_EQUAL_STRING("8000", s_items[0].value);

    mtc_parser_destroy(ps);
}

TEST_CASE("mtc_parser: empty data_items accepts all", "[mtc_xml_parser]")
{
    reset_captured();
    mtc_parse_state_t *ps = mtc_parser_create(NULL, NULL, 0, capture_cb, NULL);
    TEST_ASSERT_NOT_NULL(ps);

    mtc_parser_feed(ps, MULTI_ITEM_XML, strlen(MULTI_ITEM_XML));

    TEST_ASSERT_EQUAL(3, s_item_count);

    mtc_parser_destroy(ps);
}

TEST_CASE("mtc_parser: mtc_device filter skips non-matching DeviceStream", "[mtc_xml_parser]")
{
    reset_captured();
    mtc_parse_state_t *ps = mtc_parser_create("Machine-B", NULL, 0, capture_cb, NULL);
    TEST_ASSERT_NOT_NULL(ps);

    mtc_parser_feed(ps, TWO_DEVICE_XML, strlen(TWO_DEVICE_XML));

    TEST_ASSERT_EQUAL(1, s_item_count);
    TEST_ASSERT_EQUAL_STRING("ssB", s_items[0].data_item_id);
    TEST_ASSERT_EQUAL_STRING("7000", s_items[0].value);

    mtc_parser_destroy(ps);
}

TEST_CASE("mtc_parser: condition category elements", "[mtc_xml_parser]")
{
    reset_captured();
    mtc_parse_state_t *ps = mtc_parser_create(NULL, NULL, 0, capture_cb, NULL);
    TEST_ASSERT_NOT_NULL(ps);

    mtc_parser_feed(ps, CONDITION_XML, strlen(CONDITION_XML));

    TEST_ASSERT_EQUAL(3, s_item_count);

    TEST_ASSERT_EQUAL_STRING("Normal", s_items[0].elem_name);
    TEST_ASSERT_EQUAL_STRING("all clear", s_items[0].value);
    TEST_ASSERT_EQUAL_STRING("Condition", s_items[0].category);

    TEST_ASSERT_EQUAL_STRING("Warning", s_items[1].elem_name);
    TEST_ASSERT_EQUAL_STRING("overtemp", s_items[1].value);

    TEST_ASSERT_EQUAL_STRING("Fault", s_items[2].elem_name);
    TEST_ASSERT_EQUAL_STRING("spindle jam", s_items[2].value);

    mtc_parser_destroy(ps);
}

TEST_CASE("mtc_parser: chunked input across multiple feed calls", "[mtc_xml_parser]")
{
    reset_captured();
    mtc_parse_state_t *ps = mtc_parser_create(NULL, NULL, 0, capture_cb, NULL);
    TEST_ASSERT_NOT_NULL(ps);

    const char *xml = MINIMAL_CURRENT_XML;
    size_t total = strlen(xml);

    /* Feed in small chunks of 37 bytes (prime number to stress boundaries) */
    size_t offset = 0;
    while (offset < total) {
        size_t chunk = 37;
        if (offset + chunk > total) chunk = total - offset;
        mtc_parser_feed(ps, xml + offset, chunk);
        offset += chunk;
    }

    TEST_ASSERT_EQUAL(1, s_item_count);
    TEST_ASSERT_EQUAL_STRING("SpindleSpeed", s_items[0].elem_name);
    TEST_ASSERT_EQUAL_STRING("12000", s_items[0].value);
    TEST_ASSERT_EQUAL(42, mtc_parser_get_next_sequence(ps));

    mtc_parser_destroy(ps);
}

TEST_CASE("mtc_parser: long value truncated at MTC_VALUE_BUF_LEN-1", "[mtc_xml_parser]")
{
    reset_captured();
    mtc_parse_state_t *ps = mtc_parser_create(NULL, NULL, 0, capture_cb, NULL);
    TEST_ASSERT_NOT_NULL(ps);

    /* Build XML with a value longer than MTC_VALUE_BUF_LEN */
    char long_value[128];
    memset(long_value, 'X', sizeof(long_value) - 1);
    long_value[sizeof(long_value) - 1] = '\0';

    char xml[1024];
    snprintf(xml, sizeof(xml),
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
        "<MTConnectStreams>"
        "<Header nextSequence=\"1\"/>"
        "<Streams>"
        "<DeviceStream name=\"D1\">"
        "<ComponentStream name=\"C1\">"
        "<Events>"
        "<Message dataItemId=\"m1\" timestamp=\"2024-01-01T00:00:00Z\">%s</Message>"
        "</Events>"
        "</ComponentStream>"
        "</DeviceStream>"
        "</Streams>"
        "</MTConnectStreams>",
        long_value);

    mtc_parser_feed(ps, xml, strlen(xml));

    TEST_ASSERT_EQUAL(1, s_item_count);
    TEST_ASSERT_EQUAL(MTC_VALUE_BUF_LEN - 1, (int)strlen(s_items[0].value));

    mtc_parser_destroy(ps);
}

TEST_CASE("mtc_parser: UNAVAILABLE text content", "[mtc_xml_parser]")
{
    reset_captured();
    mtc_parse_state_t *ps = mtc_parser_create(NULL, NULL, 0, capture_cb, NULL);
    TEST_ASSERT_NOT_NULL(ps);

    const char *xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
        "<MTConnectStreams>"
        "<Header nextSequence=\"5\"/>"
        "<Streams>"
        "<DeviceStream name=\"D1\">"
        "<ComponentStream name=\"Spindle\">"
        "<Samples>"
        "<SpindleSpeed dataItemId=\"ss1\" timestamp=\"2024-01-01T00:00:00Z\">UNAVAILABLE</SpindleSpeed>"
        "</Samples>"
        "</ComponentStream>"
        "</DeviceStream>"
        "</Streams>"
        "</MTConnectStreams>";

    mtc_parser_feed(ps, xml, strlen(xml));

    TEST_ASSERT_EQUAL(1, s_item_count);
    TEST_ASSERT_EQUAL_STRING("UNAVAILABLE", s_items[0].value);

    mtc_parser_destroy(ps);
}

TEST_CASE("mtc_parser: reset allows reuse for new document", "[mtc_xml_parser]")
{
    reset_captured();
    mtc_parse_state_t *ps = mtc_parser_create(NULL, NULL, 0, capture_cb, NULL);
    TEST_ASSERT_NOT_NULL(ps);

    /* Parse first document */
    mtc_parser_feed(ps, MINIMAL_CURRENT_XML, strlen(MINIMAL_CURRENT_XML));
    TEST_ASSERT_EQUAL(1, s_item_count);
    TEST_ASSERT_EQUAL(42, mtc_parser_get_next_sequence(ps));

    /* Reset and parse second */
    reset_captured();
    mtc_parser_reset(ps);
    TEST_ASSERT_EQUAL(-1, mtc_parser_get_next_sequence(ps));

    mtc_parser_feed(ps, MULTI_ITEM_XML, strlen(MULTI_ITEM_XML));
    TEST_ASSERT_EQUAL(3, s_item_count);
    TEST_ASSERT_EQUAL(100, mtc_parser_get_next_sequence(ps));

    mtc_parser_destroy(ps);
}

TEST_CASE("mtc_parser: NULL parser handles gracefully", "[mtc_xml_parser]")
{
    /* Should not crash */
    mtc_parser_reset(NULL);
    mtc_parser_feed(NULL, "data", 4);
    TEST_ASSERT_EQUAL(-1, mtc_parser_get_next_sequence(NULL));
    mtc_parser_destroy(NULL);
}
