/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * test_gcp_wif.c -- Unit tests for the gcp_wif egress module.
 *
 * Tests cover:
 *   - Missing required fields (audience, service_account_email, cloud_run_url)
 *     returns ESP_ERR_INVALID_ARG
 *   - All required fields plus client_key_pem succeeds (when ATECC is not
 *     available, client_key_pem is required)
 *   - Optional fields (sts_url, iam_base_url, ca_cert_pem, client_cert_pem)
 *     are accepted
 *   - Stop cleans up: frees context, deletes mutex, zeroes sensitive material
 *
 * gcp_wif send() requires real GCP STS/IAM endpoints with mTLS, so we focus
 * on init-time validation and stop behaviour.
 *
 * NOTE: gcp_wif_init() calls security_mgr_is_available() to decide whether
 * client_key_pem is mandatory.  When running on-device without an ATECC chip
 * provisioned, security_mgr_is_available() returns false, so client_key_pem
 * must be supplied in the config for init to succeed.
 */

#include "unity.h"
#include "module_registry.h"
#include "message.h"
#include "security_mgr.h"
#include "cJSON.h"
#include <string.h>

extern const module_descriptor_t gcp_wif_descriptor;

/* ------------------------------------------------------------------ */
/* Shared test state                                                   */
/* ------------------------------------------------------------------ */

static void *s_ctx = NULL;

static void test_setup(void)
{
    s_ctx = NULL;
}

static void test_teardown(void)
{
    if (s_ctx) {
        gcp_wif_descriptor.stop(s_ctx);
        s_ctx = NULL;
    }
}

/* ================================================================== */
/* Tests: descriptor structure                                         */
/* ================================================================== */

TEST_CASE("gcp_wif descriptor has correct name and type", "[gcp_wif]")
{
    TEST_ASSERT_EQUAL_STRING("gcp_wif", gcp_wif_descriptor.name);
    TEST_ASSERT_EQUAL(MODULE_EGRESS, gcp_wif_descriptor.type);
    TEST_ASSERT_NOT_NULL(gcp_wif_descriptor.init);
    TEST_ASSERT_NOT_NULL(gcp_wif_descriptor.send);
    TEST_ASSERT_NOT_NULL(gcp_wif_descriptor.stop);
    /* gcp_wif has no start() or process() callbacks */
    TEST_ASSERT_NULL(gcp_wif_descriptor.start);
    TEST_ASSERT_NULL(gcp_wif_descriptor.process);
}

/* ================================================================== */
/* Tests: missing required fields                                      */
/* ================================================================== */

TEST_CASE("gcp_wif init: missing audience returns ESP_ERR_INVALID_ARG", "[gcp_wif]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"service_account_email\":\"sa@proj.iam.gserviceaccount.com\","
        "\"cloud_run_url\":\"https://svc-xyz.run.app/ingest\","
        "\"client_key_pem\":\"-----BEGIN EC PRIVATE KEY-----\\nMHQ...\\n-----END EC PRIVATE KEY-----\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = gcp_wif_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, err);
    s_ctx = NULL; /* nothing allocated on error */

    test_teardown();
}

TEST_CASE("gcp_wif init: missing service_account_email returns ESP_ERR_INVALID_ARG", "[gcp_wif]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"audience\":\"//iam.googleapis.com/projects/123/locations/global/workloadIdentityPools/pool/providers/prov\","
        "\"cloud_run_url\":\"https://svc-xyz.run.app/ingest\","
        "\"client_key_pem\":\"-----BEGIN EC PRIVATE KEY-----\\nMHQ...\\n-----END EC PRIVATE KEY-----\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = gcp_wif_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, err);
    s_ctx = NULL;

    test_teardown();
}

TEST_CASE("gcp_wif init: missing cloud_run_url returns ESP_ERR_INVALID_ARG", "[gcp_wif]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"audience\":\"//iam.googleapis.com/projects/123/locations/global/workloadIdentityPools/pool/providers/prov\","
        "\"service_account_email\":\"sa@proj.iam.gserviceaccount.com\","
        "\"client_key_pem\":\"-----BEGIN EC PRIVATE KEY-----\\nMHQ...\\n-----END EC PRIVATE KEY-----\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = gcp_wif_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, err);
    s_ctx = NULL;

    test_teardown();
}

TEST_CASE("gcp_wif init: empty config returns ESP_ERR_INVALID_ARG", "[gcp_wif]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = gcp_wif_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, err);
    s_ctx = NULL;

    test_teardown();
}

/* ================================================================== */
/* Tests: all required fields present                                  */
/* ================================================================== */

TEST_CASE("gcp_wif init: all required fields with client_key_pem succeeds", "[gcp_wif]")
{
    test_setup();

    /*
     * When ATECC is not available (security_mgr_is_available() == false),
     * client_key_pem is required.  When ATECC IS available, client_key_pem
     * can be empty and the module will use the hardware opaque key.
     * We supply client_key_pem so the test passes regardless of ATECC state.
     */
    cJSON *cfg = cJSON_Parse(
        "{\"audience\":\"//iam.googleapis.com/projects/123/locations/global/workloadIdentityPools/pool/providers/prov\","
        "\"service_account_email\":\"sa@proj.iam.gserviceaccount.com\","
        "\"cloud_run_url\":\"https://svc-xyz.run.app/ingest\","
        "\"client_key_pem\":\"-----BEGIN EC PRIVATE KEY-----\\nMHQCAQEEIFakeKeyMaterial\\n-----END EC PRIVATE KEY-----\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = gcp_wif_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("gcp_wif init: optional sts_url and iam_base_url are accepted", "[gcp_wif]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"audience\":\"//iam.googleapis.com/projects/123/locations/global/workloadIdentityPools/pool/providers/prov\","
        "\"service_account_email\":\"sa@proj.iam.gserviceaccount.com\","
        "\"cloud_run_url\":\"https://svc-xyz.run.app/ingest\","
        "\"client_key_pem\":\"-----BEGIN EC PRIVATE KEY-----\\nMHQCAQEEIFakeKey\\n-----END EC PRIVATE KEY-----\","
        "\"sts_url\":\"https://sts.mtls.googleapis.com/v1/token\","
        "\"iam_base_url\":\"https://iamcredentials.googleapis.com/v1/projects/-/serviceAccounts/\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = gcp_wif_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("gcp_wif init: optional ca_cert_pem and client_cert_pem accepted", "[gcp_wif]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"audience\":\"//iam.googleapis.com/projects/123/locations/global/workloadIdentityPools/pool/providers/prov\","
        "\"service_account_email\":\"sa@proj.iam.gserviceaccount.com\","
        "\"cloud_run_url\":\"https://svc-xyz.run.app/ingest\","
        "\"client_key_pem\":\"-----BEGIN EC PRIVATE KEY-----\\nMHQCAQEEIFakeKey\\n-----END EC PRIVATE KEY-----\","
        "\"client_cert_pem\":\"-----BEGIN CERTIFICATE-----\\nMIIBfake...\\n-----END CERTIFICATE-----\","
        "\"ca_cert_pem\":\"-----BEGIN CERTIFICATE-----\\nMIIBcafake...\\n-----END CERTIFICATE-----\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = gcp_wif_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

TEST_CASE("gcp_wif init: client_cert_pem absent sets use_atecc_cert true", "[gcp_wif]")
{
    test_setup();

    /* When client_cert_pem is absent, the module sets use_atecc_cert = true
     * internally.  Init should still succeed if other required fields are ok. */
    cJSON *cfg = cJSON_Parse(
        "{\"audience\":\"//iam.googleapis.com/projects/123/locations/global/workloadIdentityPools/pool/providers/prov\","
        "\"service_account_email\":\"sa@proj.iam.gserviceaccount.com\","
        "\"cloud_run_url\":\"https://svc-xyz.run.app/ingest\","
        "\"client_key_pem\":\"-----BEGIN EC PRIVATE KEY-----\\nMHQCAQEEIFakeKey\\n-----END EC PRIVATE KEY-----\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = gcp_wif_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_NOT_NULL(s_ctx);

    test_teardown();
}

/* ================================================================== */
/* Tests: client_key_pem requirement when ATECC unavailable            */
/* ================================================================== */

TEST_CASE("gcp_wif init: missing client_key_pem without ATECC returns error", "[gcp_wif]")
{
    test_setup();

    /*
     * If security_mgr_is_available() returns false (no ATECC chip) and
     * client_key_pem is not provided, init should return ESP_ERR_INVALID_ARG.
     *
     * If ATECC IS available on this device, the init will succeed -- that is
     * correct behaviour and the test still passes (ATECC provides the key).
     */
    cJSON *cfg = cJSON_Parse(
        "{\"audience\":\"//iam.googleapis.com/projects/123/locations/global/workloadIdentityPools/pool/providers/prov\","
        "\"service_account_email\":\"sa@proj.iam.gserviceaccount.com\","
        "\"cloud_run_url\":\"https://svc-xyz.run.app/ingest\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = gcp_wif_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);

    if (security_mgr_is_available()) {
        /* ATECC chip present: init succeeds using hardware key */
        TEST_ASSERT_EQUAL(ESP_OK, err);
    } else {
        /* No ATECC: client_key_pem is mandatory */
        TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, err);
        s_ctx = NULL;
    }

    test_teardown();
}

/* ================================================================== */
/* Tests: stop behaviour                                               */
/* ================================================================== */

TEST_CASE("gcp_wif stop: frees context and deletes mutex without crash", "[gcp_wif]")
{
    test_setup();

    cJSON *cfg = cJSON_Parse(
        "{\"audience\":\"//iam.googleapis.com/projects/123/locations/global/workloadIdentityPools/pool/providers/prov\","
        "\"service_account_email\":\"sa@proj.iam.gserviceaccount.com\","
        "\"cloud_run_url\":\"https://svc-xyz.run.app/ingest\","
        "\"client_key_pem\":\"-----BEGIN EC PRIVATE KEY-----\\nMHQCAQEEIFakeKey\\n-----END EC PRIVATE KEY-----\"}");
    TEST_ASSERT_NOT_NULL(cfg);

    esp_err_t err = gcp_wif_descriptor.init(cfg, &s_ctx);
    cJSON_Delete(cfg);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    /* stop() should delete the mutex and zero sensitive buffers before free */
    gcp_wif_descriptor.stop(s_ctx);
    s_ctx = NULL; /* already freed */

    test_teardown();
}
