/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "battery_monitor.h"

#include <string.h>
#include "esp_log.h"
#include "driver/i2c_master.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "battery";

/* MAX17048G I2C address (fixed) */
#define MAX17048_ADDR       0x36
#define I2C_PORT            I2C_NUM_0   /* shared with ATECC608B and OLED */
#define I2C_TIMEOUT_MS      50

/* Register addresses */
#define REG_VCELL           0x02
#define REG_SOC             0x04
#define REG_MODE            0x06
#define REG_VERSION         0x08
#define REG_CONFIG          0x0C
#define REG_CRATE           0x16
#define REG_STATUS          0x1A
#define REG_CMD             0xFE

/* CONFIG: RCOMP=0x97 (default), SLEEP=0, ALSC=0, ALRT=0, ATHD=0x1B → alert at 5% SOC */
#define CONFIG_DEFAULT      0x971B

/* STATUS bits */
#define STATUS_RI           (1 << 8)    /* Reset Indicator — set after POR */
#define STATUS_ALRT_MASK    0x003F      /* All alert flag bits */

static i2c_master_dev_handle_t s_dev;
static SemaphoreHandle_t       s_mutex;
static bool                    s_available = false;
static uint16_t                s_version   = 0;
static volatile bool           s_alert_pending = false;

/* ---- I2C helpers ---- */

static esp_err_t reg_write(uint8_t reg, uint16_t value)
{
    uint8_t buf[3] = { reg, (uint8_t)(value >> 8), (uint8_t)(value & 0xFF) };
    return i2c_master_transmit(s_dev, buf, sizeof(buf), I2C_TIMEOUT_MS);
}

static esp_err_t reg_read(uint8_t reg, uint16_t *out)
{
    uint8_t tx = reg;
    uint8_t rx[2];
    esp_err_t ret = i2c_master_transmit_receive(s_dev, &tx, 1, rx, 2, I2C_TIMEOUT_MS);
    if (ret == ESP_OK) {
        *out = ((uint16_t)rx[0] << 8) | rx[1];
    }
    return ret;
}

/* ---- Alert ISR ---- */

static void IRAM_ATTR alert_isr_handler(void *arg)
{
    s_alert_pending = true;
}

static void handle_pending_alert(void)
{
    if (!s_alert_pending) return;
    s_alert_pending = false;

    uint16_t status = 0;
    if (reg_read(REG_STATUS, &status) != ESP_OK) return;

    if (status & STATUS_RI) {
        ESP_LOGW(TAG, "MAX17048 power-on reset detected");
    }
    if (status & (1 << 5)) {
        ESP_LOGW(TAG, "Battery SOC dropped below alert threshold!");
    }
    if (status & (1 << 2)) {
        ESP_LOGW(TAG, "Battery voltage reset alert");
    }
    if (status & (1 << 3)) {
        ESP_LOGW(TAG, "Battery voltage low alert");
    }

    /* Clear all alert flags: write STATUS with alert bits = 0, preserve non-alert bits */
    reg_write(REG_STATUS, status & ~STATUS_ALRT_MASK);

    /* Clear ALRT bit in CONFIG */
    uint16_t cfg = 0;
    if (reg_read(REG_CONFIG, &cfg) == ESP_OK) {
        reg_write(REG_CONFIG, cfg & ~(1 << 5));
    }
}

/* ---- Public API ---- */

esp_err_t battery_monitor_init(int alert_gpio)
{
    s_mutex = xSemaphoreCreateMutex();
    if (!s_mutex) return ESP_ERR_NO_MEM;

    i2c_master_bus_handle_t bus;
    esp_err_t ret = i2c_master_get_bus_handle(I2C_PORT, &bus);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to get I2C bus: %s", esp_err_to_name(ret));
        return ret;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = MAX17048_ADDR,
        .scl_speed_hz    = 400000,
    };
    ret = i2c_master_bus_add_device(bus, &dev_cfg, &s_dev);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to add MAX17048 device: %s", esp_err_to_name(ret));
        return ret;
    }

    /* Verify chip presence via VERSION register */
    ret = reg_read(REG_VERSION, &s_version);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "MAX17048 not responding (addr 0x%02X): %s",
                 MAX17048_ADDR, esp_err_to_name(ret));
        return ESP_ERR_NOT_FOUND;
    }

    /* Clear Reset Indicator and any stale alert flags in STATUS */
    uint16_t status = 0;
    reg_read(REG_STATUS, &status);
    reg_write(REG_STATUS, status & ~STATUS_ALRT_MASK);

    /* Write CONFIG: RCOMP, 5% SOC alert threshold */
    ret = reg_write(REG_CONFIG, CONFIG_DEFAULT);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "CONFIG write failed: %s", esp_err_to_name(ret));
    }

    /* Optional alert GPIO */
    if (alert_gpio >= 0) {
        gpio_config_t io = {
            .pin_bit_mask = (1ULL << alert_gpio),
            .mode         = GPIO_MODE_INPUT,
            .pull_up_en   = GPIO_PULLUP_ENABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type    = GPIO_INTR_NEGEDGE,
        };
        gpio_config(&io);
        gpio_install_isr_service(0);
        gpio_isr_handler_add(alert_gpio, alert_isr_handler, NULL);
    }

    s_available = true;
    ESP_LOGI(TAG, "MAX17048G initialized (version 0x%04X, I2C addr 0x%02X)",
             s_version, MAX17048_ADDR);
    return ESP_OK;
}

esp_err_t battery_monitor_read(battery_data_t *out)
{
    if (!s_available || !out) return ESP_ERR_INVALID_STATE;

    xSemaphoreTake(s_mutex, portMAX_DELAY);

    handle_pending_alert();

    uint16_t vcell = 0, soc = 0;
    uint16_t crate_u = 0;
    esp_err_t ret = reg_read(REG_VCELL, &vcell);
    if (ret == ESP_OK) ret = reg_read(REG_SOC, &soc);
    if (ret == ESP_OK) ret = reg_read(REG_CRATE, &crate_u);

    xSemaphoreGive(s_mutex);

    if (ret != ESP_OK) return ret;

    /* VCELL: bits[15:4] × 1.25mV → voltage_mv = (vcell >> 4) × 5 / 4 */
    out->voltage_mv    = (uint32_t)(vcell >> 4) * 5 / 4;
    out->soc_pct       = (uint8_t)(soc >> 8);
    out->soc_frac_256  = (uint8_t)(soc & 0xFF);
    out->crate_raw     = (int16_t)crate_u;

    return ESP_OK;
}

uint32_t battery_monitor_get_voltage_mv(void)
{
    battery_data_t d;
    return (battery_monitor_read(&d) == ESP_OK) ? d.voltage_mv : 0;
}

uint8_t battery_monitor_get_soc(void)
{
    battery_data_t d;
    return (battery_monitor_read(&d) == ESP_OK) ? d.soc_pct : 0;
}

bool battery_monitor_is_available(void)
{
    return s_available;
}

bool battery_monitor_is_charging(void)
{
    battery_data_t d;
    if (battery_monitor_read(&d) != ESP_OK) return false;
    /* CRATE > 5 raw ≈ 1 %/hr minimum to filter noise */
    return d.crate_raw > 5;
}

uint16_t battery_monitor_get_version(void)
{
    return s_version;
}
