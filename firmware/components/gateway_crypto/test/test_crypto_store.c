/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * crypto_store unit tests.
 *
 * All tests run in dev-mode fallback (zero key, software AES-256-GCM) because
 * the ATECC608B secure element is not present in CI.
 * crypto_store_init(true) is called at the start of every test case so each
 * case is independent.
 */
#include "unity.h"
#include "crypto_store.h"
#include <string.h>
#include <stdint.h>

/* ---- helpers ------------------------------------------------------------- */

static void init_dev_mode(void)
{
    esp_err_t err = crypto_store_init(true);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_TRUE(crypto_store_is_available());
}

/* ---- Round-trip ---------------------------------------------------------- */

TEST_CASE("encrypt then decrypt recovers original plaintext", "[crypto_store]")
{
    init_dev_mode();

    const char *plaintext = "secret";
    char enc_buf[CRYPTO_STORE_MAX_ENC_LEN(6)];
    size_t enc_len = 0;

    esp_err_t err = crypto_store_encrypt(plaintext, enc_buf, sizeof(enc_buf), &enc_len);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_GREATER_THAN(0, enc_len);

    /* Output must start with the v1b prefix (slot 13 KDF) */
    TEST_ASSERT_EQUAL_STRING_LEN(CRYPTO_STORE_ENC_V1B_PREFIX, enc_buf,
                                 CRYPTO_STORE_ENC_V1B_PREFIX_LEN);

    char dec_buf[32];
    err = crypto_store_decrypt(enc_buf, dec_buf, sizeof(dec_buf));
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_EQUAL_STRING(plaintext, dec_buf);
}

/* ---- Salt randomness ----------------------------------------------------- */

TEST_CASE("two encryptions of the same plaintext yield different tokens", "[crypto_store]")
{
    init_dev_mode();

    const char *plaintext = "abc";
    char enc1[CRYPTO_STORE_MAX_ENC_LEN(3)];
    char enc2[CRYPTO_STORE_MAX_ENC_LEN(3)];
    size_t len1 = 0, len2 = 0;

    TEST_ASSERT_EQUAL(ESP_OK,
        crypto_store_encrypt(plaintext, enc1, sizeof(enc1), &len1));
    TEST_ASSERT_EQUAL(ESP_OK,
        crypto_store_encrypt(plaintext, enc2, sizeof(enc2), &len2));

    /* Both tokens must decrypt correctly but must not be identical */
    TEST_ASSERT_NOT_EQUAL(0, strcmp(enc1, enc2));
}

/* ---- Tamper detection ---------------------------------------------------- */

TEST_CASE("flipping a byte in the base64 payload causes decrypt to fail", "[crypto_store]")
{
    init_dev_mode();

    const char *plaintext = "tamper-me";
    char enc_buf[CRYPTO_STORE_MAX_ENC_LEN(9)];
    size_t enc_len = 0;

    TEST_ASSERT_EQUAL(ESP_OK,
        crypto_store_encrypt(plaintext, enc_buf, sizeof(enc_buf), &enc_len));

    /*
     * The base64 payload starts immediately after the "$enc:v1b:" prefix.
     * Flip a byte in the middle of it to corrupt either the tag or
     * the ciphertext.
     */
    char *b64_start = enc_buf + CRYPTO_STORE_ENC_V1B_PREFIX_LEN;
    size_t b64_len  = strlen(b64_start);
    TEST_ASSERT_GREATER_THAN(0, b64_len);

    /* Pick the middle character and increment its value by 1 (wrapping
     * within printable base64 alphabet is not required — any corruption
     * of the binary blob after decoding is sufficient to break the GCM tag). */
    size_t flip_pos = b64_len / 2;
    b64_start[flip_pos] = (b64_start[flip_pos] == 'Z') ? 'A' : (b64_start[flip_pos] + 1);

    char dec_buf[64];
    esp_err_t err = crypto_store_decrypt(enc_buf, dec_buf, sizeof(dec_buf));
    TEST_ASSERT_NOT_EQUAL(ESP_OK, err);
}

/* ---- Prefix validation --------------------------------------------------- */

TEST_CASE("decrypt of a plain string without enc prefix returns INVALID_ARG", "[crypto_store]")
{
    init_dev_mode();

    char dec_buf[64];
    esp_err_t err = crypto_store_decrypt("plaintext", dec_buf, sizeof(dec_buf));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, err);
}

/* ---- Empty plaintext round-trip ----------------------------------------- */

TEST_CASE("empty plaintext round-trips correctly", "[crypto_store]")
{
    init_dev_mode();

    const char *plaintext = "";
    char enc_buf[CRYPTO_STORE_MAX_ENC_LEN(0)];
    size_t enc_len = 0;

    esp_err_t err = crypto_store_encrypt(plaintext, enc_buf, sizeof(enc_buf), &enc_len);
    TEST_ASSERT_EQUAL(ESP_OK, err);

    char dec_buf[16];
    err = crypto_store_decrypt(enc_buf, dec_buf, sizeof(dec_buf));
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_EQUAL_STRING("", dec_buf);
}

/* ---- Large plaintext (simulated PEM key) --------------------------------- */

TEST_CASE("round-trip with a 2048-byte plaintext succeeds", "[crypto_store]")
{
    init_dev_mode();

    /* Fill with printable characters to simulate a PEM-encoded key body. */
    static char large_plain[2049];
    memset(large_plain, 'A', sizeof(large_plain) - 1);
    large_plain[sizeof(large_plain) - 1] = '\0';

    char *enc_buf = malloc(CRYPTO_STORE_MAX_ENC_LEN(2048));
    TEST_ASSERT_NOT_NULL(enc_buf);
    size_t enc_len = 0;

    esp_err_t err = crypto_store_encrypt(large_plain, enc_buf,
                                         CRYPTO_STORE_MAX_ENC_LEN(2048), &enc_len);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_GREATER_THAN(0, enc_len);

    char *dec_buf = malloc(2049);
    TEST_ASSERT_NOT_NULL(dec_buf);

    err = crypto_store_decrypt(enc_buf, dec_buf, 2049);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_EQUAL_STRING(large_plain, dec_buf);

    free(enc_buf);
    free(dec_buf);
}

/* ---- Buffer-too-small ---------------------------------------------------- */

TEST_CASE("encrypt with undersized output buffer returns ESP_ERR_NO_MEM", "[crypto_store]")
{
    init_dev_mode();

    char tiny_buf[4]; /* Far too small for any encrypted token */
    size_t out_len = 0;

    esp_err_t err = crypto_store_encrypt("secret", tiny_buf, sizeof(tiny_buf), &out_len);
    TEST_ASSERT_EQUAL(ESP_ERR_NO_MEM, err);
}

/* ---- crypto_store_is_encrypted helper ------------------------------------ */

TEST_CASE("is_encrypted returns true for v1/v1b/v2 tokens, false for plain/NULL", "[crypto_store]")
{
    /* is_encrypted is a pure inline function — no init required. */
    TEST_ASSERT_TRUE(crypto_store_is_encrypted("$enc:v1:abc"));
    TEST_ASSERT_TRUE(crypto_store_is_encrypted("$enc:v1b:abc"));
    TEST_ASSERT_TRUE(crypto_store_is_encrypted("$enc:v2:abc"));
    TEST_ASSERT_FALSE(crypto_store_is_encrypted("plain"));
    TEST_ASSERT_FALSE(crypto_store_is_encrypted(""));
    TEST_ASSERT_FALSE(crypto_store_is_encrypted(NULL));
}

/* ---- active_aes_slot default ---------------------------------------------- */

TEST_CASE("active_aes_slot defaults to 6", "[crypto_store]")
{
    init_dev_mode();
    TEST_ASSERT_EQUAL(6, crypto_store_active_aes_slot());
}

/* ---- crypto_store_is_encrypt_request helper ------------------------------ */

TEST_CASE("is_encrypt_request returns true only for $encrypt: prefix", "[crypto_store]")
{
    TEST_ASSERT_TRUE(crypto_store_is_encrypt_request("$encrypt:abc"));
    TEST_ASSERT_TRUE(crypto_store_is_encrypt_request("$encrypt:"));
    TEST_ASSERT_FALSE(crypto_store_is_encrypt_request("$enc:v1:abc"));
    TEST_ASSERT_FALSE(crypto_store_is_encrypt_request("plain"));
    TEST_ASSERT_FALSE(crypto_store_is_encrypt_request(""));
    TEST_ASSERT_FALSE(crypto_store_is_encrypt_request(NULL));
}
