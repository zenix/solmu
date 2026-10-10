/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * OTA model unit tests.
 *
 * ota_model_init() creates AND starts an MQTT client internally, so calling
 * it without a real broker produces connection errors.  Unit tests only verify
 * argument validation and the "stop when not initialised" safety path.
 * Full OTA model transfer is covered by the system tests (ST-series).
 */
#include "unity.h"
#include "ota_model.h"

TEST_CASE("ota_model_init rejects NULL broker", "[ota_model]")
{
    esp_err_t err = ota_model_init(NULL);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, err);
}

TEST_CASE("ota_model_stop is safe when not initialised", "[ota_model]")
{
    /* Calling stop without a prior init must not crash */
    ota_model_stop();
}
