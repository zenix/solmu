/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Wi-Fi provisioning unit tests.
 *
 * wifi_prov_is_provisioned() checks the s_connected flag which is false
 * before wifi_prov_init() is called.  wifi_prov_wait_connected() blocks
 * on an event group, so we test it with a short timeout to verify the
 * timeout path.
 *
 * NOTE: wifi_prov_init() calls esp_netif_init(), esp_wifi_init(), and
 * esp_wifi_start(), which require the default event loop to be created
 * and NVS to be initialised.  Full init tests are gated behind
 * wifi_prov_init() and may fail in minimal test environments.
 */
#include "unity.h"
#include "wifi_prov.h"
#include "esp_event.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

TEST_CASE("wifi_prov_is_provisioned returns false before init", "[wifi_prov]")
{
    /*
     * Before wifi_prov_init() is called, the static s_connected flag
     * is false, so is_provisioned must return false.
     */
    TEST_ASSERT_FALSE(wifi_prov_is_provisioned());
}

TEST_CASE("wifi_prov_wait_connected times out with short timeout", "[wifi_prov]")
{
    /*
     * Initialise the NVS and default event loop (required by wifi_prov),
     * then call wifi_prov_init() so the event group is created.
     * With no AP to connect to, wait_connected should time out.
     */
    esp_err_t nvs_err = nvs_flash_init();
    if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES ||
        nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_err = nvs_flash_init();
    }
    TEST_ASSERT_EQUAL(ESP_OK, nvs_err);

    /* Create default event loop if not already created */
    esp_err_t loop_err = esp_event_loop_create_default();
    /* ESP_ERR_INVALID_STATE means the loop already exists -- that is fine */
    TEST_ASSERT(loop_err == ESP_OK || loop_err == ESP_ERR_INVALID_STATE);

    esp_err_t err = wifi_prov_init();
    TEST_ASSERT_EQUAL(ESP_OK, err);

    /* Short timeout -- no real AP, so this must time out */
    err = wifi_prov_wait_connected(500);
    TEST_ASSERT_EQUAL(ESP_ERR_TIMEOUT, err);
}
