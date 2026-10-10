/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "esp_err.h"
#include <stdint.h>
#include <stddef.h>

/*
 * Firmware OTA using esp_https_ota.
 *
 * Uses A/B partitions with rollback support:
 * - Downloads firmware image from URL
 * - ECDSA P-256 signature verification via ATECC608B slot 10
 *   (mandatory when ATECC is present; skipped if ATECC unavailable)
 * - Writes to inactive OTA partition
 * - Marks new partition as boot target
 * - Reboots; if new firmware fails, bootloader rolls back
 *
 * NOTE: Secure Boot V2 (eFuse) is NOT currently enabled. If enabled in the
 * future, esp_https_ota_finish() would add a second verification layer.
 *
 * @param url        URL of the firmware image (HTTP or HTTPS).
 * @param signature  64-byte ECDSA P-256 signature over SHA-256 of the image.
 *                   Required when ATECC is available; rejected if missing.
 *                   Pass NULL only for devices without ATECC hardware.
 * @param sig_len    Length of signature buffer (must be 64 if non-NULL).
 */
esp_err_t ota_firmware_start(const char *url,
                             const uint8_t *signature, size_t sig_len);
esp_err_t ota_firmware_mark_valid(void);
esp_err_t ota_firmware_rollback(void);
