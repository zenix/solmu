/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Device registry unit tests. Setup: device_registry_init(). Teardown: device_registry_clear(). */
#include "unity.h"
#include "device_registry.h"
#include "cJSON.h"
#include <string.h>

TEST_CASE("device_registry load from JSON and find", "[device_registry]")
{
    device_registry_init();
    device_registry_clear();
    const char *json = "[{\"id\":\"s1\",\"label\":\"Sensor 1\"},{\"id\":\"s2\",\"tags\":\"room=kitchen\"}]";
    cJSON *arr = cJSON_Parse(json);
    TEST_ASSERT_NOT_NULL(arr);
    TEST_ASSERT_EQUAL(ESP_OK, device_registry_load_from_json(arr));
    cJSON_Delete(arr);

    TEST_ASSERT_EQUAL(2, device_registry_count());
    const device_entry_t *d1 = device_registry_find("s1");
    const device_entry_t *d2 = device_registry_find("s2");
    TEST_ASSERT_NOT_NULL(d1);
    TEST_ASSERT_NOT_NULL(d2);
    TEST_ASSERT_EQUAL_STRING("s1", d1->id);
    TEST_ASSERT_EQUAL_STRING("Sensor 1", d1->label);
    TEST_ASSERT_EQUAL_STRING("s2", d2->id);
    TEST_ASSERT_EQUAL_STRING("room=kitchen", d2->tags);
    TEST_ASSERT_NULL(device_registry_find("nonexistent"));
}

TEST_CASE("device_registry update_seen", "[device_registry]")
{
    device_registry_init();
    device_registry_clear();
    const char *json = "[{\"id\":\"s1\"}]";
    cJSON *arr = cJSON_Parse(json);
    TEST_ASSERT_NOT_NULL(arr);
    TEST_ASSERT_EQUAL(ESP_OK, device_registry_load_from_json(arr));
    cJSON_Delete(arr);

    const device_entry_t *d = device_registry_find("s1");
    TEST_ASSERT_NOT_NULL(d);
    TEST_ASSERT_EQUAL(0, d->last_seen_ms);
    device_registry_update_seen("s1");
    d = device_registry_find("s1");
    TEST_ASSERT_NOT_NULL(d);
    TEST_ASSERT_GREATER_THAN(0, d->last_seen_ms);
}

TEST_CASE("device_registry find_by_hw_addr", "[device_registry]")
{
    device_registry_init();
    device_registry_clear();
    const char *json =
        "[{\"id\":\"ruuvi_kitchen\",\"hw_addr\":\"AA:BB:CC:DD:EE:01\"},"
        " {\"id\":\"ruuvi_garage\",\"hw_addr\":\"AA:BB:CC:DD:EE:02\"},"
        " {\"id\":\"no_mac_device\"}]";
    cJSON *arr = cJSON_Parse(json);
    TEST_ASSERT_NOT_NULL(arr);
    TEST_ASSERT_EQUAL(ESP_OK, device_registry_load_from_json(arr));
    cJSON_Delete(arr);

    /* Exact match */
    const device_entry_t *d = device_registry_find_by_hw_addr("AA:BB:CC:DD:EE:01");
    TEST_ASSERT_NOT_NULL(d);
    TEST_ASSERT_EQUAL_STRING("ruuvi_kitchen", d->id);

    /* Case-insensitive match */
    d = device_registry_find_by_hw_addr("aa:bb:cc:dd:ee:02");
    TEST_ASSERT_NOT_NULL(d);
    TEST_ASSERT_EQUAL_STRING("ruuvi_garage", d->id);

    /* Not found */
    TEST_ASSERT_NULL(device_registry_find_by_hw_addr("FF:FF:FF:FF:FF:FF"));

    /* NULL input */
    TEST_ASSERT_NULL(device_registry_find_by_hw_addr(NULL));
}

TEST_CASE("device_registry clear", "[device_registry]")
{
    device_registry_init();
    device_registry_clear();
    const char *json = "[{\"id\":\"s1\"}]";
    cJSON *arr = cJSON_Parse(json);
    TEST_ASSERT_NOT_NULL(arr);
    TEST_ASSERT_EQUAL(ESP_OK, device_registry_load_from_json(arr));
    cJSON_Delete(arr);
    TEST_ASSERT_EQUAL(1, device_registry_count());
    device_registry_clear();
    TEST_ASSERT_EQUAL(0, device_registry_count());
    TEST_ASSERT_NULL(device_registry_find("s1"));
}
