/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * OTA firmware unit tests.
 *
 * IMPORTANT: Never call ota_firmware_start() with a real URL in tests --
 * on success it reboots the device.  We only test NULL-rejection and
 * mark_valid / rollback behaviour on non-OTA boot partitions.
 */
#include "unity.h"
#include "ota_firmware.h"

TEST_CASE("ota_firmware_start rejects NULL URL", "[ota_firmware]")
{
    esp_err_t err = ota_firmware_start(NULL, NULL, 0);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, err);
}

TEST_CASE("ota_firmware_mark_valid succeeds on non-OTA boot", "[ota_firmware]")
{
    /*
     * When the device did not boot from an OTA partition (factory boot or
     * partition state is not PENDING_VERIFY), mark_valid is a no-op that
     * returns ESP_OK.
     */
    esp_err_t err = ota_firmware_mark_valid();
    TEST_ASSERT_EQUAL(ESP_OK, err);
}

TEST_CASE("ota_firmware_rollback on non-OTA boot", "[ota_firmware]")
{
    /*
     * Rollback on a non-OTA boot (factory partition) will fail because
     * there is no previous OTA partition to roll back to.  The exact
     * error depends on the partition table layout; we just verify it
     * does not crash and returns a non-OK status.
     *
     * WARNING: if this test somehow succeeds it will reboot the device.
     * On factory-only partition tables it is safe because the call fails.
     */
    esp_err_t err = ota_firmware_rollback();
    TEST_ASSERT_NOT_EQUAL(ESP_OK, err);
}
