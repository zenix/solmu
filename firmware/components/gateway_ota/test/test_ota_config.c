/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * OTA config unit tests.
 *
 * ota_config_init() creates AND starts an MQTT client internally, so calling
 * it without a real broker produces connection errors.  Unit tests only verify
 * argument validation and the "stop when not initialised" safety path.
 * Full OTA lifecycle is covered by the system tests (ST-series).
 */
#include "unity.h"
#include "ota_config.h"

TEST_CASE("ota_config_init rejects NULL broker", "[ota_config]")
{
    esp_err_t err = ota_config_init(NULL);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, err);
}

TEST_CASE("ota_config_stop is safe when not initialised", "[ota_config]")
{
    /* Calling stop without a prior init must not crash */
    ota_config_stop();
}
