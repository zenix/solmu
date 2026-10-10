/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Pipeline router integration test. Uses test_ingress and test_egress mocks; no external services. */
#include "unity.h"
#include "message.h"
#include "dead_letter.h"
#include "device_registry.h"
#include "pipeline_router.h"
#include "module_registry.h"
#include "gateway_filters.h"
#include "test_mocks.h"
#include <string.h>

static const char *s_config_json =
    "{"
    "\"devices\":[],"
    "\"pipelines\":[{"
    "\"id\":\"test_pipe\","
    "\"exec\":\"dedicated\","
    "\"ingress\":{\"type\":\"test_ingress\",\"config\":{}},"
    "\"stages\":[{\"type\":\"filter\",\"name\":\"range_check\",\"config\":{\"field\":\"value\",\"min\":0,\"max\":100}}],"
    "\"egress\":[{\"type\":\"test_egress\",\"config\":{}}]"
    "}]"
    "}";

static void pipeline_router_setup(void)
{
    msg_pool_init();
    dlq_init();
    device_registry_init();
    gateway_filters_register_modules();
    test_ingress_register();
    test_egress_register();
    test_egress_clear();
    cJSON *cfg = cJSON_Parse(s_config_json);
    TEST_ASSERT_NOT_NULL(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, pipeline_router_init(cfg));
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, pipeline_router_start());
}

TEST_CASE("pipeline_router message flows to egress", "[pipeline_router]")
{
    pipeline_router_setup();
    test_ingress_push_message("{\"value\":50}", "test/topic");
    vTaskDelay(pdMS_TO_TICKS(200));
    TEST_ASSERT_EQUAL(1, test_egress_get_count());
    const char *payload = test_egress_get_payload(0);
    TEST_ASSERT_NOT_NULL(payload);
    TEST_ASSERT_TRUE(strstr(payload, "50") != NULL);
    pipeline_router_stop();
}

TEST_CASE("pipeline_router filtered message does not reach egress", "[pipeline_router]")
{
    pipeline_router_setup();
    test_egress_clear();
    test_ingress_push_message("{\"value\":150}", "test/topic");  /* out of range */
    vTaskDelay(pdMS_TO_TICKS(200));
    TEST_ASSERT_EQUAL(0, test_egress_get_count());
    TEST_ASSERT_EQUAL(1, dlq_count());
    pipeline_router_stop();
}
