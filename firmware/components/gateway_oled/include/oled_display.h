/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "esp_err.h"

/**
 * Initialize the SSD1306 OLED display on the shared I2C bus.
 * Must be called AFTER security_mgr_init() (which sets up I2C).
 */
esp_err_t oled_display_init(void);

/**
 * Clear the entire display.
 */
void oled_display_clear(void);

/**
 * Draw a string at the given page (row 0-7) and column (pixel 0-127).
 * Uses a built-in 6x8 font.
 */
void oled_display_draw_string(uint8_t page, uint8_t col, const char *str);

/**
 * Flush the internal framebuffer to the display.
 */
void oled_display_update(void);
