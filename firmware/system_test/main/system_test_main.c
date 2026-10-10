/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file system_test_main.c
 * @brief System test firmware entry point.
 *
 * Boots the full gateway stack (all real ingress, egress, filter, and transform
 * modules) and loads the pipeline configuration from NVS. The host-side test
 * scripts pre-populate the NVS partition with the scenario-specific JSON config
 * before each run.
 *
 * Serial sentinels emitted for host scripts to parse:
 *   [SYSTEST] pipeline ready   — pipeline(s) started, MQTT connection incoming
 *   [SYSTEST] dlq:<n>          — current DLQ entry count (logged every second)
 */

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_event.h"

#include "config_manager.h"
#include "message.h"
#include "module_registry.h"
#include "device_registry.h"
#include "pipeline_router.h"
#include "dead_letter.h"
#include "wifi_prov.h"
#include "brownout_diag.h"
#include "diag_reporter.h"
#include "serial_cli.h"
#include "gateway_ingress.h"
#include "gateway_egress.h"
#include "gateway_filters.h"
#include "gateway_transforms.h"
#include "security_mgr.h"
#include "crypto_store.h"
#include "ota_config.h"
#include "ota_model.h"
#include "ota_firmware_mqtt.h"
#include "ota_push_server.h"
#include "vpn_mgr.h"

static const char *TAG = "systest";

/**
 * @brief Periodic monitoring task.
 *
 * Logs the current DLQ count every second using the [SYSTEST] prefix so host
 * scripts can reliably grep and parse it without needing to send interactive
 * serial commands.
 */
static void systest_monitor_task(void *arg)
{
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(2000));
        ESP_LOGI(TAG, "[SYSTEST] dlq:%d", dlq_count());
    }
}

void app_main(void)
{
    brownout_diag_boot_check();

    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "  IoT Edge Gateway — System Test");
    ESP_LOGI(TAG, "========================================");

    /* NVS init — erase only if the partition is corrupt, not on every boot,
     * so the scenario config written by the host script is preserved. */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS needs erase (no free pages or new version)");
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ESP_ERROR_CHECK(esp_event_loop_create_default());

    ESP_LOGI(TAG, "[1/9] Initializing message pool...");
    ESP_ERROR_CHECK(msg_pool_init());

    ESP_LOGI(TAG, "[2/9] Initializing dead-letter queue...");
    ESP_ERROR_CHECK(dlq_init());

    ESP_LOGI(TAG, "[3/9] Initializing security manager...");
    ret = security_mgr_init();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Security manager init failed (%s) — continuing without HW crypto",
                 esp_err_to_name(ret));
    }

    /* Credential encryption — must be after security_mgr, before config_manager */
    {
        bool dev_fallback = false;
#if defined(CONFIG_CRYPTO_STORE_DEV_MODE_FALLBACK)
        dev_fallback = true;
#endif
        ret = crypto_store_init(dev_fallback);
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "Crypto store init failed (%s) — credentials will not be encrypted",
                     esp_err_to_name(ret));
        }
    }

    ESP_LOGI(TAG, "[4/9] Initializing device registry...");
    ESP_ERROR_CHECK(device_registry_init());

    ESP_LOGI(TAG, "[5/9] Network init...");
    ret = wifi_prov_init();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "wifi_prov_init failed (%s) — network tests will fail",
                 esp_err_to_name(ret));
    } else {
        /* Block until connected or 30-second timeout */
        ret = wifi_prov_wait_connected(30000);
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "Wi-Fi connect timeout — network tests will fail");
        } else {
            ESP_LOGI(TAG, "Wi-Fi connected");
        }
    }

    brownout_diag_register();

    ESP_LOGI(TAG, "[6/9] Loading pipeline configuration from NVS...");
    ESP_ERROR_CHECK(config_manager_init());
    cJSON *cfg = config_manager_get();
    if (!cfg) {
        ESP_LOGE(TAG, "No configuration found — check NVS partition image");
        /* Sit in a loop so the host can see the error in serial log */
        for (;;) {
            vTaskDelay(pdMS_TO_TICKS(5000));
        }
    }

    /* Explicitly load device entries so device_filter and device_auth work. */
    const cJSON *devices = cJSON_GetObjectItem(cfg, "devices");
    if (cJSON_IsArray(devices)) {
        esp_err_t dev_err = device_registry_load_from_json(devices);
        if (dev_err != ESP_OK) {
            ESP_LOGW(TAG, "device_registry_load_from_json: %s", esp_err_to_name(dev_err));
        } else {
            ESP_LOGI(TAG, "Loaded %d device(s) from config", device_registry_count());
        }
    }

    /* VPN tunnel (WireGuard) — init from config, start background task */
    {
        esp_err_t vpn_err = vpn_mgr_init(cfg);
        if (vpn_err != ESP_OK) {
            ESP_LOGW(TAG, "VPN init failed (%s) — continuing without VPN",
                     esp_err_to_name(vpn_err));
        } else if (vpn_mgr_is_configured()) {
            vpn_err = vpn_mgr_start();
            if (vpn_err != ESP_OK) {
                ESP_LOGW(TAG, "VPN start failed (%s)", esp_err_to_name(vpn_err));
            }
        }
    }

    /* Start OTA services if an ota_broker is configured at the top level.
     * When the ATECC608C is absent, security_mgr_is_available() returns false
     * and HMAC verification is bypassed — development mode. */
    {
        const cJSON *ota_broker = cJSON_GetObjectItem(cfg, "ota_broker");
        if (cJSON_IsString(ota_broker) && ota_broker->valuestring[0] != '\0') {
            const char *broker_uri = ota_broker->valuestring;
            esp_err_t ota_err = ota_config_init(broker_uri);
            if (ota_err != ESP_OK) {
                ESP_LOGW(TAG, "Config OTA init failed (%s)", esp_err_to_name(ota_err));
            }
            ota_err = ota_model_init(broker_uri);
            if (ota_err != ESP_OK) {
                ESP_LOGW(TAG, "Model OTA init failed (%s)", esp_err_to_name(ota_err));
            }
            ota_err = ota_firmware_mqtt_init(broker_uri);
            if (ota_err != ESP_OK) {
                ESP_LOGW(TAG, "Firmware OTA MQTT init failed (%s)", esp_err_to_name(ota_err));
            }
        } else {
            ESP_LOGI(TAG, "No 'ota_broker' in config — OTA services disabled");
        }
        
        /* Start OTA Push Server if configured */
        const cJSON *ota_push = cJSON_GetObjectItem(cfg, "ota_push");
        if (ota_push && cJSON_IsTrue(cJSON_GetObjectItem(ota_push, "enabled"))) {
            esp_err_t push_err = ota_push_server_init(ota_push);
            if (push_err != ESP_OK) {
                ESP_LOGW(TAG, "OTA push server init failed (%s)", esp_err_to_name(push_err));
            }
        }
    }

    ESP_LOGI(TAG, "[7/9] Registering modules...");
    gateway_ingress_register_modules();
    gateway_egress_register_modules();
    gateway_filters_register_modules();
    gateway_transforms_register_modules();
    module_registry_dump();

    ESP_LOGI(TAG, "[8/9] Starting pipeline router...");

    /* Block until VPN is connected (or timeout / not configured) */
    if (vpn_mgr_is_configured()) {
        vpn_mgr_wait_connected(CONFIG_GATEWAY_VPN_CONNECT_TIMEOUT);
    }

    ret = pipeline_router_init(cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "pipeline_router_init failed: %s", esp_err_to_name(ret));
        for (;;) {
            vTaskDelay(pdMS_TO_TICKS(5000));
        }
    }
    ESP_ERROR_CHECK(pipeline_router_start());
    cJSON_Delete(cfg);

    /* Emit the sentinel line that host scripts wait for. */
    ESP_LOGI(TAG, "[SYSTEST] pipeline ready");

    ESP_LOGI(TAG, "[9/9] Starting diagnostics and CLI...");
    diag_reporter_init();
    ESP_ERROR_CHECK(serial_cli_init());

    /* Launch the DLQ monitoring task so host scripts can read DLQ counts. */
    xTaskCreatePinnedToCore(systest_monitor_task, "systest_mon",
                            2048, NULL, tskIDLE_PRIORITY + 1, NULL, 0);

    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "  System test firmware ready");
    ESP_LOGI(TAG, "  Modules:   %d registered", module_registry_count());
    ESP_LOGI(TAG, "  Pipelines: %d configured", pipeline_router_count());
    ESP_LOGI(TAG, "  Devices:   %d registered", device_registry_count());
    ESP_LOGI(TAG, "  Free heap: %lu bytes", (unsigned long)esp_get_free_heap_size());
    ESP_LOGI(TAG, "========================================");
}
