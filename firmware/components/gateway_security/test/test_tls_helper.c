/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * TLS helper unit tests.
 *
 * security_mgr_init() is NOT called because atcab_init() performs blocking
 * I2C communication that can hang in unit-test environments.  Without init,
 * s_atecc_present is false, so TLS helper functions that depend on the
 * device certificate return ESP_ERR_NOT_FOUND.  Full TLS/mTLS integration
 * is validated by system tests.
 */
#include "unity.h"
#include "tls_helper.h"
#include "security_mgr.h"
#include <string.h>

TEST_CASE("get_device_cert_pem returns NOT_FOUND before init", "[tls_helper]")
{
    char pem_buf[TLS_HELPER_PEM_CERT_MAX];
    size_t out_len = 0;
    esp_err_t err = tls_helper_get_device_cert_pem(pem_buf, sizeof(pem_buf), &out_len);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);
    TEST_ASSERT_EQUAL(0, out_len);
}

TEST_CASE("configure_mtls returns NOT_FOUND before init", "[tls_helper]")
{
    esp_tls_cfg_t tls_cfg;
    memset(&tls_cfg, 0, sizeof(tls_cfg));
    char pem_buf[TLS_HELPER_PEM_CERT_MAX];
    esp_err_t err = tls_helper_configure_mtls(&tls_cfg, pem_buf, sizeof(pem_buf));
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);
}

TEST_CASE("cleanup handles NULL tls_cfg safely", "[tls_helper]")
{
    /* Must not crash when passed NULL */
    tls_helper_cleanup(NULL);
}

TEST_CASE("cleanup clears client cert pointers", "[tls_helper]")
{
    esp_tls_cfg_t tls_cfg;
    memset(&tls_cfg, 0, sizeof(tls_cfg));
    /* Simulate a configured state */
    tls_cfg.clientcert_pem_buf   = (const unsigned char *)"fake";
    tls_cfg.clientcert_pem_bytes = 5;

    tls_helper_cleanup(&tls_cfg);

    TEST_ASSERT_NULL(tls_cfg.clientcert_pem_buf);
    TEST_ASSERT_EQUAL(0, tls_cfg.clientcert_pem_bytes);
}

TEST_CASE("get_device_cert_pem rejects NULL parameters", "[tls_helper]")
{
    char pem_buf[64];
    size_t out_len = 0;

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      tls_helper_get_device_cert_pem(NULL, 64, &out_len));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      tls_helper_get_device_cert_pem(pem_buf, 0, &out_len));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      tls_helper_get_device_cert_pem(pem_buf, 64, NULL));
}

TEST_CASE("configure_mtls rejects NULL parameters", "[tls_helper]")
{
    esp_tls_cfg_t tls_cfg;
    char pem_buf[64];

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      tls_helper_configure_mtls(NULL, pem_buf, 64));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      tls_helper_configure_mtls(&tls_cfg, NULL, 64));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      tls_helper_configure_mtls(&tls_cfg, pem_buf, 0));
}
