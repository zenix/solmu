/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "esp_err.h"
#include <stdint.h>
#include <stdbool.h>

/**
 * Live readings from the MAX17048G fuel gauge.
 *
 * voltage_mv   : cell voltage in millivolts (e.g. 3820)
 * soc_pct      : state of charge, integer percent 0-100
 * soc_frac_256 : fractional SOC in 1/256 % units (add to soc_pct for full precision)
 * crate_raw    : signed rate register (1 LSB = 0.208 %/hr; positive = charging)
 */
typedef struct {
    uint32_t voltage_mv;
    uint8_t  soc_pct;
    uint8_t  soc_frac_256;
    int16_t  crate_raw;
} battery_data_t;

/**
 * Initialize the MAX17048 on the shared I2C bus (I2C_NUM_0, SDA=6, SCL=7).
 * Must be called AFTER security_mgr_init() which creates the I2C master bus.
 *
 * alert_gpio : GPIO connected to ALRT pin (active-low); -1 to skip ISR setup.
 *
 * Returns ESP_ERR_NOT_FOUND if the device does not respond.
 */
esp_err_t battery_monitor_init(int alert_gpio);

/**
 * Read all battery data in one I2C transaction sequence.
 * Thread-safe; may be called from any task.
 */
esp_err_t battery_monitor_read(battery_data_t *out);

/**
 * Convenience accessors — each does a single register read.
 */
uint32_t battery_monitor_get_voltage_mv(void);
uint8_t  battery_monitor_get_soc(void);

/** Returns true if battery_monitor_init() succeeded. */
bool battery_monitor_is_available(void);

/** Raw chip VERSION register value (e.g. 0x0010 for MAX17048). */
uint16_t battery_monitor_get_version(void);

/**
 * Returns true if the fuel gauge reports a positive charge rate, meaning a
 * charger/VBUS is actively supplying current.  Threshold is ~1 %/hr to filter
 * noise.  Returns false if not available or reading fails.
 */
bool battery_monitor_is_charging(void);
