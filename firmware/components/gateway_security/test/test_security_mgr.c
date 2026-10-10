/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Security manager unit tests.
 *
 * These tests verify graceful degradation when the ATECC608B secure element
 * is not initialised.  security_mgr_init() calls atcab_init() which performs
 * blocking I2C communication — it is NOT called in unit tests because the
 * I2C bus timing / contention varies between test runs.  The static
 * s_atecc_present flag defaults to false, so all crypto operations return
 * ESP_ERR_NOT_FOUND.  Full ATECC integration is validated by system tests.
 */
#include "unity.h"
#include "security_mgr.h"
#include <string.h>

/* ---- Availability (before init) ----------------------------------------- */

TEST_CASE("security_mgr_is_available returns false before init", "[security_mgr]")
{
    TEST_ASSERT_FALSE(security_mgr_is_available());
}

/* ---- ECDSA ---------------------------------------------------------------- */

TEST_CASE("ecdsa_sign returns NOT_FOUND before init", "[security_mgr]")
{
    uint8_t digest[32] = { 0 };
    uint8_t signature[64] = { 0 };
    esp_err_t err = security_mgr_ecdsa_sign(digest, signature);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);
}

TEST_CASE("ecdsa_verify returns NOT_FOUND before init", "[security_mgr]")
{
    uint8_t digest[32] = { 0 };
    uint8_t signature[64] = { 0 };
    esp_err_t err = security_mgr_ecdsa_verify(digest, signature, ATECC_SLOT_FW_SIGN_PUBKEY);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);
}

/* ---- HMAC ----------------------------------------------------------------- */

TEST_CASE("hmac_sha256 returns NOT_FOUND before init", "[security_mgr]")
{
    uint8_t data[] = "test payload";
    uint8_t hmac[32] = { 0 };
    esp_err_t err = security_mgr_hmac_sha256(ATECC_SLOT_CONFIG_HMAC,
                                              data, sizeof(data) - 1, hmac);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);
}

TEST_CASE("hmac_verify returns NOT_FOUND before init", "[security_mgr]")
{
    uint8_t data[] = "test payload";
    uint8_t expected[32] = { 0 };
    esp_err_t err = security_mgr_hmac_verify(ATECC_SLOT_CONFIG_HMAC,
                                              data, sizeof(data) - 1, expected);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);
}

/* ---- NULL parameter validation ------------------------------------------- */

TEST_CASE("hmac_sha256 NULL data returns NOT_FOUND (ATECC absent path)", "[security_mgr]")
{
    /*
     * Without ATECC the function returns NOT_FOUND before reaching the
     * NULL-data check.  This confirms the guard order is safe.
     */
    uint8_t hmac[32];
    esp_err_t err = security_mgr_hmac_sha256(ATECC_SLOT_CONFIG_HMAC,
                                              NULL, 0, hmac);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);
}

/* ---- Certificate / public key -------------------------------------------- */

TEST_CASE("get_device_cert returns NOT_FOUND before init", "[security_mgr]")
{
    uint8_t cert_buf[64];
    size_t cert_len = sizeof(cert_buf);
    esp_err_t err = security_mgr_get_device_cert(cert_buf, &cert_len);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);
}

TEST_CASE("get_pubkey returns NOT_FOUND before init", "[security_mgr]")
{
    uint8_t pubkey[64];
    esp_err_t err = security_mgr_get_pubkey(pubkey);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);
}
