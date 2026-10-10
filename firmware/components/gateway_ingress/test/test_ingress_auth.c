/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * test_ingress_auth.c — Unit tests for ingress_auth atecc_slot routing.
 *
 * Tests:
 *   - Loading atecc_slot from JSON config (valid slots 4/5, invalid, absent)
 *   - Mixed configs: some devices with atecc_slot, some with psk_hex
 *   - Software PSK authenticate path (atecc_slot == -1)
 *   - ATECC-required path rejects when hardware unavailable (atecc_slot >= 0)
 *
 * ATECC hardware is not present in the test environment, so only the
 * software path and "ATECC unavailable" rejection are tested here.
 * Hardware HMAC is covered by system tests ST035 on real hardware.
 */

#include "unity.h"
#include "ingress_auth.h"
#include "security_mgr.h"
#include "cJSON.h"
#include <string.h>

/* ------------------------------------------------------------------ */
/* test_load_atecc_slot_4: valid atecc_slot = 4                        */
/* ------------------------------------------------------------------ */
TEST_CASE("ingress_auth: load atecc_slot=4", "[ingress_auth]")
{
    const char *json_str =
        "{\"dev1\": {\"method\": \"psk\", \"atecc_slot\": 4}}";
    cJSON *auth = cJSON_Parse(json_str);
    TEST_ASSERT_NOT_NULL(auth);

    ingress_auth_store_t store;
    TEST_ASSERT_EQUAL(ESP_OK, ingress_auth_load(&store, auth));
    TEST_ASSERT_EQUAL(1, store.count);
    TEST_ASSERT_TRUE(store.enabled);

    const ingress_auth_entry_t *e = ingress_auth_find(&store, "dev1");
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_EQUAL(INGRESS_AUTH_PSK, e->method);
    TEST_ASSERT_EQUAL(4, e->atecc_slot);

    cJSON_Delete(auth);
}

/* ------------------------------------------------------------------ */
/* test_load_atecc_slot_5: valid atecc_slot = 5                        */
/* ------------------------------------------------------------------ */
TEST_CASE("ingress_auth: load atecc_slot=5", "[ingress_auth]")
{
    const char *json_str =
        "{\"dev2\": {\"method\": \"psk\", \"atecc_slot\": 5}}";
    cJSON *auth = cJSON_Parse(json_str);
    TEST_ASSERT_NOT_NULL(auth);

    ingress_auth_store_t store;
    TEST_ASSERT_EQUAL(ESP_OK, ingress_auth_load(&store, auth));

    const ingress_auth_entry_t *e = ingress_auth_find(&store, "dev2");
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_EQUAL(5, e->atecc_slot);

    cJSON_Delete(auth);
}

/* ------------------------------------------------------------------ */
/* test_load_atecc_slot_invalid: atecc_slot = 3 → rejected → -1        */
/* ------------------------------------------------------------------ */
TEST_CASE("ingress_auth: load invalid atecc_slot=3 defaults to -1", "[ingress_auth]")
{
    const char *json_str =
        "{\"dev3\": {\"method\": \"psk\", \"atecc_slot\": 3}}";
    cJSON *auth = cJSON_Parse(json_str);
    TEST_ASSERT_NOT_NULL(auth);

    ingress_auth_store_t store;
    TEST_ASSERT_EQUAL(ESP_OK, ingress_auth_load(&store, auth));

    const ingress_auth_entry_t *e = ingress_auth_find(&store, "dev3");
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_EQUAL(-1, e->atecc_slot);

    cJSON_Delete(auth);
}

/* ------------------------------------------------------------------ */
/* test_load_no_atecc_slot: JSON without atecc_slot → -1               */
/* ------------------------------------------------------------------ */
TEST_CASE("ingress_auth: load without atecc_slot defaults to -1", "[ingress_auth]")
{
    const char *json_str =
        "{\"dev4\": {\"method\": \"psk\", \"psk\": \"mysecret\"}}";
    cJSON *auth = cJSON_Parse(json_str);
    TEST_ASSERT_NOT_NULL(auth);

    ingress_auth_store_t store;
    TEST_ASSERT_EQUAL(ESP_OK, ingress_auth_load(&store, auth));

    const ingress_auth_entry_t *e = ingress_auth_find(&store, "dev4");
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_EQUAL(-1, e->atecc_slot);
    TEST_ASSERT_EQUAL(8, e->secret_len);  /* "mysecret" = 8 bytes */

    cJSON_Delete(auth);
}

/* ------------------------------------------------------------------ */
/* test_load_mixed: one device with atecc_slot, one with psk_hex       */
/* ------------------------------------------------------------------ */
TEST_CASE("ingress_auth: load mixed atecc_slot and psk_hex", "[ingress_auth]")
{
    const char *json_str =
        "{"
        "  \"hw_dev\": {\"method\": \"psk\", \"atecc_slot\": 4},"
        "  \"sw_dev\": {\"method\": \"psk\", \"psk_hex\": \"aabbccdd\"}"
        "}";
    cJSON *auth = cJSON_Parse(json_str);
    TEST_ASSERT_NOT_NULL(auth);

    ingress_auth_store_t store;
    TEST_ASSERT_EQUAL(ESP_OK, ingress_auth_load(&store, auth));
    TEST_ASSERT_EQUAL(2, store.count);

    const ingress_auth_entry_t *hw = ingress_auth_find(&store, "hw_dev");
    TEST_ASSERT_NOT_NULL(hw);
    TEST_ASSERT_EQUAL(4, hw->atecc_slot);
    TEST_ASSERT_EQUAL(0, hw->secret_len);  /* no psk_hex for ATECC device */

    const ingress_auth_entry_t *sw = ingress_auth_find(&store, "sw_dev");
    TEST_ASSERT_NOT_NULL(sw);
    TEST_ASSERT_EQUAL(-1, sw->atecc_slot);
    TEST_ASSERT_EQUAL(4, sw->secret_len);  /* "aabbccdd" = 4 bytes decoded */

    cJSON_Delete(auth);
}

/* ------------------------------------------------------------------ */
/* test_authenticate_software_psk: atecc_slot=-1 → software compare    */
/* ------------------------------------------------------------------ */
TEST_CASE("ingress_auth: authenticate software PSK (atecc_slot=-1)", "[ingress_auth]")
{
    const char *json_str =
        "{\"sensor\": {\"method\": \"psk\", \"psk\": \"secret123\"}}";
    cJSON *auth = cJSON_Parse(json_str);
    TEST_ASSERT_NOT_NULL(auth);

    ingress_auth_store_t store;
    TEST_ASSERT_EQUAL(ESP_OK, ingress_auth_load(&store, auth));

    /* Correct credential */
    esp_err_t err = ingress_auth_authenticate(
        &store, "sensor", (const uint8_t *)"secret123", 9);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    /* Wrong credential */
    err = ingress_auth_authenticate(
        &store, "sensor", (const uint8_t *)"wrongpass", 9);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, err);

    /* Wrong length */
    err = ingress_auth_authenticate(
        &store, "sensor", (const uint8_t *)"short", 5);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, err);

    cJSON_Delete(auth);
}

/* ------------------------------------------------------------------ */
/* test_authenticate_atecc_unavailable: atecc_slot=4, no ATECC hw      */
/* ------------------------------------------------------------------ */
/* ------------------------------------------------------------------ */
/* test_load_userpass: method "userpass" with username and password     */
/* ------------------------------------------------------------------ */
TEST_CASE("ingress_auth: load userpass with username and password", "[ingress_auth]")
{
    const char *json_str =
        "{\"broker1\": {\"method\": \"userpass\","
        " \"username\": \"gwuser\", \"password\": \"gwpass123\"}}";
    cJSON *auth = cJSON_Parse(json_str);
    TEST_ASSERT_NOT_NULL(auth);

    ingress_auth_store_t store;
    TEST_ASSERT_EQUAL(ESP_OK, ingress_auth_load(&store, auth));
    TEST_ASSERT_EQUAL(1, store.count);
    TEST_ASSERT_TRUE(store.enabled);

    const ingress_auth_entry_t *e = ingress_auth_find(&store, "broker1");
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_EQUAL(INGRESS_AUTH_USERPASS, e->method);
    TEST_ASSERT_EQUAL_STRING("gwuser", e->username);
    TEST_ASSERT_EQUAL_STRING("gwpass123", e->password);
    TEST_ASSERT_EQUAL(0, e->secret_len);  /* no psk/token */

    cJSON_Delete(auth);
}

/* ------------------------------------------------------------------ */
/* test_authenticate_userpass: validates password credential            */
/* ------------------------------------------------------------------ */
TEST_CASE("ingress_auth: authenticate userpass with correct password", "[ingress_auth]")
{
    const char *json_str =
        "{\"dev1\": {\"method\": \"userpass\","
        " \"username\": \"user\", \"password\": \"pass\"}}";
    cJSON *auth = cJSON_Parse(json_str);
    TEST_ASSERT_NOT_NULL(auth);

    ingress_auth_store_t store;
    TEST_ASSERT_EQUAL(ESP_OK, ingress_auth_load(&store, auth));

    /* Correct password */
    esp_err_t err = ingress_auth_authenticate(
        &store, "dev1", (const uint8_t *)"pass", 4);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    cJSON_Delete(auth);
}

TEST_CASE("ingress_auth: authenticate userpass with wrong password", "[ingress_auth]")
{
    const char *json_str =
        "{\"dev1\": {\"method\": \"userpass\","
        " \"username\": \"user\", \"password\": \"pass\"}}";
    cJSON *auth = cJSON_Parse(json_str);
    TEST_ASSERT_NOT_NULL(auth);

    ingress_auth_store_t store;
    TEST_ASSERT_EQUAL(ESP_OK, ingress_auth_load(&store, auth));

    /* Wrong password */
    esp_err_t err = ingress_auth_authenticate(
        &store, "dev1", (const uint8_t *)"wrong", 5);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, err);

    /* Wrong length */
    err = ingress_auth_authenticate(
        &store, "dev1", (const uint8_t *)"pa", 2);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, err);

    cJSON_Delete(auth);
}

/* ------------------------------------------------------------------ */
/* test_load_mixed_userpass_and_psk: userpass + psk coexist             */
/* ------------------------------------------------------------------ */
TEST_CASE("ingress_auth: load mixed userpass and psk entries", "[ingress_auth]")
{
    const char *json_str =
        "{"
        "  \"broker\": {\"method\": \"userpass\","
        "    \"username\": \"gwuser\", \"password\": \"gwpass\"},"
        "  \"sensor\": {\"method\": \"psk\", \"psk\": \"secret123\"}"
        "}";
    cJSON *auth = cJSON_Parse(json_str);
    TEST_ASSERT_NOT_NULL(auth);

    ingress_auth_store_t store;
    TEST_ASSERT_EQUAL(ESP_OK, ingress_auth_load(&store, auth));
    TEST_ASSERT_EQUAL(2, store.count);

    const ingress_auth_entry_t *up = ingress_auth_find(&store, "broker");
    TEST_ASSERT_NOT_NULL(up);
    TEST_ASSERT_EQUAL(INGRESS_AUTH_USERPASS, up->method);
    TEST_ASSERT_EQUAL_STRING("gwuser", up->username);

    const ingress_auth_entry_t *psk = ingress_auth_find(&store, "sensor");
    TEST_ASSERT_NOT_NULL(psk);
    TEST_ASSERT_EQUAL(INGRESS_AUTH_PSK, psk->method);
    TEST_ASSERT_EQUAL(9, psk->secret_len);

    cJSON_Delete(auth);
}

TEST_CASE("ingress_auth: atecc_slot=4 rejects when ATECC unavailable", "[ingress_auth]")
{
    const char *json_str =
        "{\"hw_sensor\": {\"method\": \"psk\", \"atecc_slot\": 4}}";
    cJSON *auth = cJSON_Parse(json_str);
    TEST_ASSERT_NOT_NULL(auth);

    ingress_auth_store_t store;
    TEST_ASSERT_EQUAL(ESP_OK, ingress_auth_load(&store, auth));

    /*
     * In the test environment, security_mgr_is_available() returns false
     * (no ATECC chip). A device configured with atecc_slot >= 0 must
     * fail with ESP_ERR_INVALID_STATE — no silent fallback to software.
     */
    esp_err_t err = ingress_auth_authenticate(
        &store, "hw_sensor", (const uint8_t *)"anything", 8);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, err);

    cJSON_Delete(auth);
}
