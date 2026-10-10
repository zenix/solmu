/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_event.h"
#include "esp_ota_ops.h"
#include "config_manager.h"
#include "message.h"
#include "module_registry.h"
#include "device_registry.h"
#include "pipeline_router.h"
#include "dead_letter.h"
#include "security_mgr.h"
#include "crypto_store.h"
#include "wifi_prov.h"
#include "diag_reporter.h"
#include "brownout_diag.h"
#include "serial_cli.h"
#include "ota_firmware.h"
#include "ota_firmware_mqtt.h"
#include "ota_config.h"
#include "ota_model.h"
#include "ota_push_server.h"
#include "gateway_ingress.h"
#include "gateway_egress.h"
#include "gateway_filters.h"
#include "gateway_transforms.h"
#include "vpn_mgr.h"
#include "oled_display.h"
#include "battery_monitor.h"
#include "esp_system.h"
#include "soc/usb_serial_jtag_reg.h"
#include "driver/usb_serial_jtag.h"
#include "driver/gpio.h"

/* ESP32-C6 USB Serial JTAG pins — IO MUX defaults to pull-up when PHY disabled */
#define USB_DPLUS_GPIO  GPIO_NUM_13
#define USB_DMINUS_GPIO GPIO_NUM_12

static const char *TAG = "main";
static bool s_oled_ok = false;

/* Restore threshold: CRATE > +5 means charger is active = USB reconnected */
#define USB_CHARGE_CRATE_THRESHOLD (5)

static void usb_power_mgr_task(void *arg)
{
    uint8_t  disc_fast         = 0;   /* !usb_conn debounce — fires in ~2 s */
    uint8_t  disc_crate        = 0;   /* !usb_conn + CRATE<-5 debounce — covers wall charger */
    uint8_t  restore_count     = 0;
    bool     usb_was_connected = false; /* guard: don't count disc_fast until USB seen once */
    bool     usb_disabled    = false;
    uint16_t disabled_ticks  = 0;
    char     last_action[22] = "---";
    uint8_t  action_ticks    = 0;
    char     line[22];
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(500));

        battery_data_t d = {0};
        bool batt_ok = battery_monitor_is_available() &&
                       battery_monitor_read(&d) == ESP_OK &&
                       d.voltage_mv >= 2500;

        bool usb_conn = usb_serial_jtag_is_connected();
        if (usb_conn) usb_was_connected = true;

        if (!usb_disabled) {
            /* Fast path: USB data host gone — disable after 2 s debounce.
             * Guarded by usb_was_connected so we don't fire during the USB
             * enumeration window right after a reboot. */
            bool usb_gone  = !usb_conn && batt_ok && usb_was_connected;
            /* Slow path: CRATE confirms no wall charger — catches dumb charger removal
             * and battery-only boots where USB is never connected. */
            bool draining  = !usb_conn && batt_ok && (d.crate_raw < -5);
            disc_fast  = usb_gone  ? disc_fast  + 1 : 0;
            disc_crate = draining  ? disc_crate + 1 : 0;
            restore_count = 0;
            if (disc_fast >= 4 || disc_crate >= 4) {
                disc_fast       = 0;
                disc_crate      = 0;
                usb_disabled    = true;
                disabled_ticks  = 0;
                snprintf(last_action, sizeof(last_action), "D+ DISABLED");
                action_ticks  = 255;
                ESP_LOGW(TAG, "[USB] Disabling D+ — USB gone + CRATE=%d", d.crate_raw);
                CLEAR_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_DP_PULLUP);
                CLEAR_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_USB_PAD_ENABLE);
                /* Hi-Z both USB pins — IO MUX defaults to pull-up when PHY disabled,
                 * which leaks ~2.7V onto D+ through protection diodes */
                gpio_set_direction(USB_DPLUS_GPIO,  GPIO_MODE_DISABLE);
                gpio_pullup_dis(USB_DPLUS_GPIO);
                gpio_pulldown_dis(USB_DPLUS_GPIO);
                gpio_set_direction(USB_DMINUS_GPIO, GPIO_MODE_DISABLE);
                gpio_pullup_dis(USB_DMINUS_GPIO);
                gpio_pulldown_dis(USB_DMINUS_GPIO);
                ESP_LOGW(TAG, "[USB] D+ and D- Hi-Z — D+ voltage should now be 0V");
            }
        } else {
            /* Fast path: positive CRATE means USB charger is actively pushing current */
            bool charging = batt_ok && (d.crate_raw > USB_CHARGE_CRATE_THRESHOLD);
            restore_count = charging ? restore_count + 1 : 0;
            disc_fast  = 0;
            disc_crate = 0;
            if (restore_count >= 4) {
                ESP_LOGW(TAG, "[USB] Restarting — CRATE=%d charging detected", d.crate_raw);
                snprintf(last_action, sizeof(last_action), "RESTARTING...");
                if (s_oled_ok) {
                    oled_display_clear();
                    oled_display_draw_string(0, 0, "USB Power Mgr");
                    oled_display_draw_string(3, 0, "Charging detected");
                    oled_display_draw_string(5, 0, "Restarting...");
                    oled_display_update();
                }
                vTaskDelay(pdMS_TO_TICKS(500));
                esp_restart();
            }

            /* Slow path: probe D+ every 2 min to detect USB host when battery is
             * full and charger is in float mode (CRATE stays negative, fast path
             * never fires).  Re-enable D+ for 800 ms, check for SOF, then
             * re-disable if no host is present. */
            disabled_ticks++;
            if (disabled_ticks >= 10) {
                disabled_ticks = 0;
                ESP_LOGW(TAG, "[USB] Probing D+ for host...");
                snprintf(last_action, sizeof(last_action), "PROBING...");
                gpio_set_direction(USB_DPLUS_GPIO,  GPIO_MODE_INPUT);
                gpio_set_direction(USB_DMINUS_GPIO, GPIO_MODE_INPUT);
                SET_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_USB_PAD_ENABLE);
                SET_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_DP_PULLUP);
                vTaskDelay(pdMS_TO_TICKS(800));
                if (usb_serial_jtag_is_connected()) {
                    ESP_LOGW(TAG, "[USB] Host found on probe — restarting");
                    esp_restart();
                }
                /* No host — Hi-Z again */
                CLEAR_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_DP_PULLUP);
                CLEAR_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_USB_PAD_ENABLE);
                gpio_set_direction(USB_DPLUS_GPIO,  GPIO_MODE_DISABLE);
                gpio_pullup_dis(USB_DPLUS_GPIO);
                gpio_pulldown_dis(USB_DPLUS_GPIO);
                gpio_set_direction(USB_DMINUS_GPIO, GPIO_MODE_DISABLE);
                gpio_pullup_dis(USB_DMINUS_GPIO);
                gpio_pulldown_dis(USB_DMINUS_GPIO);
                ESP_LOGW(TAG, "[USB] No host on probe — D+ re-disabled");
                snprintf(last_action, sizeof(last_action), "D+ off");
            }
        }

        if (action_ticks > 0) {
            action_ticks--;
        } else {
            snprintf(last_action, sizeof(last_action), usb_disabled ? "D+ off" : "---");
        }

        ESP_LOGI(TAG, "[USB] usb=%s batt=%s CRATE=%d V=%umV df=%u dc=%u rc=%u st=%s",
                 usb_conn ? "Y" : "N",
                 batt_ok  ? "Y" : "N",
                 batt_ok  ? (int)d.crate_raw     : 0,
                 batt_ok  ? (unsigned)d.voltage_mv : 0u,
                 disc_fast, disc_crate, restore_count,
                 usb_disabled ? "D+off" : "D+on");

        if (!s_oled_ok) continue;

        oled_display_clear();
        oled_display_draw_string(0, 0, "USB Power Mgr");
        snprintf(line, sizeof(line), "USB: %s", usb_conn ? "connected" : "GONE");
        oled_display_draw_string(1, 0, line);
        if (batt_ok) {
            snprintf(line, sizeof(line), "CR:  %d", d.crate_raw);
            oled_display_draw_string(2, 0, line);
            snprintf(line, sizeof(line), "V:   %umV", (unsigned)d.voltage_mv);
            oled_display_draw_string(3, 0, line);
            snprintf(line, sizeof(line), "SOC: %u%%", d.soc_pct);
            oled_display_draw_string(4, 0, line);
        } else {
            oled_display_draw_string(2, 0, "batt: N/A");
        }
        snprintf(line, sizeof(line), "f%u c%u r%u [%s]",
                 disc_fast, disc_crate, restore_count,
                 usb_disabled ? "off" : "on");
        oled_display_draw_string(5, 0, line);
        oled_display_draw_string(7, 0, last_action);
        oled_display_update();
    }
}

static void oled_status(const char *status)
{
    if (!s_oled_ok) return;
    oled_display_clear();
    oled_display_draw_string(0, 0, "SOLMU Gateway");
    oled_display_draw_string(2, 0, status);
    oled_display_update();
}

void app_main(void)
{
    brownout_diag_boot_check();

    vTaskDelay(pdMS_TO_TICKS(500)); /* allow bulk capacitor to charge at power-on */

    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "  IoT Edge Gateway starting...");
    ESP_LOGI(TAG, "========================================");

    ota_firmware_mark_valid();

    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ESP_ERROR_CHECK(esp_event_loop_create_default());

    ESP_LOGI(TAG, "[1/8] Initializing message pool...");
    ESP_ERROR_CHECK(msg_pool_init());

    ESP_LOGI(TAG, "[2/8] Initializing dead-letter queue...");
    ESP_ERROR_CHECK(dlq_init());

    ESP_LOGI(TAG, "[3/8] Initializing security manager...");
    ret = security_mgr_init();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Security manager init failed (%s) — continuing without HW crypto",
                 esp_err_to_name(ret));
    }

    /* OLED display — shares I2C bus with ATECC608B */
    ret = oled_display_init();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "OLED display init failed (%s) — continuing without display",
                 esp_err_to_name(ret));
    } else {
        s_oled_ok = true;
        oled_status("Booting...");
    }

    /* MAX17048G battery fuel gauge — shares I2C bus, alert on GPIO4 */
    ret = battery_monitor_init(4);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Battery monitor init failed (%s) — continuing without fuel gauge",
                 esp_err_to_name(ret));
    }

    ESP_LOGI(TAG, "Initializing credential encryption...");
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

    ESP_LOGI(TAG, "[4/8] Initializing device registry...");
    oled_status("Devices...");
    ESP_ERROR_CHECK(device_registry_init());

    ESP_LOGI(TAG, "[5/8] Starting Wi-Fi provisioning / connection...");
    oled_status("Wi-Fi...");
    ret = wifi_prov_init();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Wi-Fi provisioning init failed (%s) — continuing offline",
                 esp_err_to_name(ret));
    }
    brownout_diag_register();

    ESP_LOGI(TAG, "[6/8] Loading configuration...");
    oled_status("Config...");
    ESP_ERROR_CHECK(config_manager_init());

    /* VPN tunnel (WireGuard) — init from config, start background task */
    {
        cJSON *vpn_cfg = config_manager_get();
        esp_err_t vpn_err = vpn_mgr_init(vpn_cfg);
        if (vpn_err != ESP_OK) {
            ESP_LOGW(TAG, "VPN init failed (%s) — continuing without VPN",
                     esp_err_to_name(vpn_err));
        } else if (vpn_mgr_is_configured()) {
            vpn_err = vpn_mgr_start();
            if (vpn_err != ESP_OK) {
                ESP_LOGW(TAG, "VPN start failed (%s)", esp_err_to_name(vpn_err));
            }
        }
        cJSON_Delete(vpn_cfg);
    }

    /* Start OTA services if an ota_broker is configured at the top level */
    {
        cJSON *boot_cfg = config_manager_get();
        const cJSON *ota_broker = boot_cfg
            ? cJSON_GetObjectItem(boot_cfg, "ota_broker") : NULL;
        if (cJSON_IsString(ota_broker) && ota_broker->valuestring[0] != '\0') {
            const char *broker_uri = ota_broker->valuestring;
            if (!security_mgr_is_available()) {
                ESP_LOGW(TAG, "OTA broker configured but security HW unavailable"
                         " — config/model OTA disabled");
            } else {
                ret = ota_config_init(broker_uri);
                if (ret != ESP_OK) {
                    ESP_LOGW(TAG, "Config OTA init failed (%s)", esp_err_to_name(ret));
                }
                ret = ota_model_init(broker_uri);
                if (ret != ESP_OK) {
                    ESP_LOGW(TAG, "Model OTA init failed (%s)", esp_err_to_name(ret));
                }
            }
            /* Firmware OTA: ATECC slot 10 ECDSA when available, no auth otherwise */
            ret = ota_firmware_mqtt_init(broker_uri);
            if (ret != ESP_OK) {
                ESP_LOGW(TAG, "Firmware OTA MQTT init failed (%s)", esp_err_to_name(ret));
            }
        } else {
            ESP_LOGI(TAG, "No 'ota_broker' in config — OTA services disabled");
        }
        
        /* Start OTA Push Server if configured */
        if (boot_cfg) {
            const cJSON *ota_push = cJSON_GetObjectItem(boot_cfg, "ota_push");
            if (ota_push && cJSON_IsTrue(cJSON_GetObjectItem(ota_push, "enabled"))) {
                ret = ota_push_server_init(ota_push);
                if (ret != ESP_OK) {
                    ESP_LOGW(TAG, "OTA push server init failed (%s)", esp_err_to_name(ret));
                }
            }
        }
        
        cJSON_Delete(boot_cfg);
    }

    ESP_LOGI(TAG, "[7/8] Discovering registered modules...");
    oled_status("Modules...");
    gateway_ingress_register_modules();
    gateway_egress_register_modules();
    gateway_filters_register_modules();
    gateway_transforms_register_modules();
    module_registry_dump();

    ESP_LOGI(TAG, "[8/8] Starting pipeline router...");

    /* Block until VPN is connected (or timeout / not configured) */
    if (vpn_mgr_is_configured()) {
        oled_status("VPN...");
        vpn_mgr_wait_connected(CONFIG_GATEWAY_VPN_CONNECT_TIMEOUT);
    }

    oled_status("Pipeline...");

    cJSON *cfg = config_manager_get();
    if (cfg) {
        ret = pipeline_router_init(cfg);
        if (ret == ESP_OK) {
            pipeline_router_start();
        } else {
            ESP_LOGW(TAG, "Pipeline router init failed: %s", esp_err_to_name(ret));
        }
        cJSON_Delete(cfg);
    } else {
        ESP_LOGW(TAG, "No pipeline config found — running idle");
    }

    /* Battery diagnostic — before REPL task starts so output isn't starved */
    {
        printf("\n[BATT] available=%s\n",
               battery_monitor_is_available() ? "YES" : "NO");
        fflush(stdout);
        if (battery_monitor_is_available()) {
            battery_data_t _bd;
            esp_err_t _bret = battery_monitor_read(&_bd);
            if (_bret == ESP_OK) {
                printf("[BATT] %lumV  SOC=%u%%  CRATE=%d  (%.3f%%/hr)\n",
                       (unsigned long)_bd.voltage_mv, _bd.soc_pct,
                       _bd.crate_raw, _bd.crate_raw * 0.208f);
                fflush(stdout);
            } else {
                printf("[BATT] read error: %d\n", _bret);
                fflush(stdout);
            }
        }
    }

    ESP_LOGI(TAG, "Starting diagnostics...");
    diag_reporter_init();
    ESP_ERROR_CHECK(serial_cli_init());

    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "  Gateway ready!");
    ESP_LOGI(TAG, "  Free heap:  %lu bytes", (unsigned long)esp_get_free_heap_size());
    ESP_LOGI(TAG, "  Min heap:   %lu bytes", (unsigned long)esp_get_minimum_free_heap_size());
    ESP_LOGI(TAG, "  Modules:    %d registered", module_registry_count());
    ESP_LOGI(TAG, "  Pipelines:  %d configured", pipeline_router_count());
    ESP_LOGI(TAG, "  Devices:    %d registered", device_registry_count());
    ESP_LOGI(TAG, "  DLQ:        %d entries", dlq_count());
    ESP_LOGI(TAG, "  Pool:       %lu / %d available",
             (unsigned long)msg_pool_available(), MSG_POOL_SIZE);
    ESP_LOGI(TAG, "========================================");

    if (s_oled_ok) {
        char line[22];
        oled_display_clear();
        oled_display_draw_string(0, 0, "SOLMU Gateway");
        oled_display_draw_string(2, 0, "Status: Ready");
        snprintf(line, sizeof(line), "Pipes:  %d", pipeline_router_count());
        oled_display_draw_string(4, 0, line);
        snprintf(line, sizeof(line), "Heap:   %luK",
                 (unsigned long)(esp_get_free_heap_size() / 1024));
        oled_display_draw_string(5, 0, line);
        if (battery_monitor_is_available()) {
            battery_data_t bat;
            if (battery_monitor_read(&bat) == ESP_OK) {
                snprintf(line, sizeof(line), "Bat:    %u%% %lumV",
                         bat.soc_pct, (unsigned long)bat.voltage_mv);
                oled_display_draw_string(6, 0, line);
                snprintf(line, sizeof(line), "CRATE:  %d", bat.crate_raw);
                oled_display_draw_string(7, 0, line);
            }
        }
        oled_display_update();
    }

    if (battery_monitor_is_available()) {
        xTaskCreate(usb_power_mgr_task, "usb_mgr", 3072, NULL, 2, NULL);
    }
}
