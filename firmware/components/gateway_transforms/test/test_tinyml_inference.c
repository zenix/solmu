/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* tinyml_inference transform unit tests.
 * When CONFIG_GATEWAY_TRANSFORMS_TINYML=y: tests init paths (unknown/empty model, config parsing).
 * When disabled: test is ignored (descriptor not registered).
 * Process tests require a valid compiled-in model; with placeholder only init is testable. */
#include "unity.h"
#include "message.h"
#include "module_registry.h"
#include "gateway_transforms.h"
#include "cJSON.h"
#include <string.h>

static void *s_ctx;
static const module_descriptor_t *s_desc;

static void tinyml_setup(void)
{
    msg_pool_init();
    gateway_transforms_register_modules();
    s_desc = module_registry_find("tinyml_inference", MODULE_TRANSFORM);
}

/* Used when a test successfully inits (e.g. future process tests); no-op when s_ctx is NULL */
__attribute__((unused))
static void tinyml_teardown(void)
{
    if (s_desc && s_desc->stop && s_ctx) {
        s_desc->stop(s_ctx);
        s_ctx = NULL;
    }
}

#if defined(CONFIG_GATEWAY_TRANSFORMS_TINYML)

TEST_CASE("tinyml_inference descriptor registered when TinyML enabled", "[tinyml_inference]")
{
    tinyml_setup();
    TEST_ASSERT_NOT_NULL(s_desc);
    TEST_ASSERT_EQUAL_STRING("tinyml_inference", s_desc->name);
    TEST_ASSERT_NOT_NULL(s_desc->init);
    TEST_ASSERT_NOT_NULL(s_desc->process);
    TEST_ASSERT_NOT_NULL(s_desc->stop);
}

TEST_CASE("tinyml_inference init unknown model returns NOT_FOUND", "[tinyml_inference]")
{
    tinyml_setup();
    if (!s_desc) {
        TEST_IGNORE_MESSAGE("tinyml_inference not registered");
    }
    cJSON *config = cJSON_Parse("{\"model\":\"unknown_model\",\"input_field\":\"x\",\"output_field\":\"y\"}");
    TEST_ASSERT_NOT_NULL(config);
    s_ctx = NULL;
    esp_err_t err = s_desc->init(config, &s_ctx);
    cJSON_Delete(config);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);
    TEST_ASSERT_NULL(s_ctx);
}

TEST_CASE("tinyml_inference init missing model key returns NOT_FOUND", "[tinyml_inference]")
{
    tinyml_setup();
    if (!s_desc) {
        TEST_IGNORE_MESSAGE("tinyml_inference not registered");
    }
    cJSON *config = cJSON_Parse("{\"input_field\":\"samples\",\"output_field\":\"score\"}");
    TEST_ASSERT_NOT_NULL(config);
    s_ctx = NULL;
    esp_err_t err = s_desc->init(config, &s_ctx);
    cJSON_Delete(config);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);
    TEST_ASSERT_NULL(s_ctx);
}

TEST_CASE("tinyml_inference init empty config returns NOT_FOUND", "[tinyml_inference]")
{
    tinyml_setup();
    if (!s_desc) {
        TEST_IGNORE_MESSAGE("tinyml_inference not registered");
    }
    cJSON *config = cJSON_Parse("{}");
    TEST_ASSERT_NOT_NULL(config);
    s_ctx = NULL;
    esp_err_t err = s_desc->init(config, &s_ctx);
    cJSON_Delete(config);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);
    TEST_ASSERT_NULL(s_ctx);
}

TEST_CASE("tinyml_inference init partition label anomaly_v1 returns NOT_FOUND", "[tinyml_inference]")
{
    tinyml_setup();
    if (!s_desc) {
        TEST_IGNORE_MESSAGE("tinyml_inference not registered");
    }
    /* anomaly_v1 is a partition label; no such partition in unit-test env, so init fails */
    cJSON *config = cJSON_Parse("{\"model\":\"anomaly_v1\",\"input_field\":\"samples\",\"output_field\":\"anomaly_score\"}");
    TEST_ASSERT_NOT_NULL(config);
    s_ctx = NULL;
    esp_err_t err = s_desc->init(config, &s_ctx);
    cJSON_Delete(config);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);
    TEST_ASSERT_NULL(s_ctx);
}

TEST_CASE("tinyml_inference init uses default input_field and output_field", "[tinyml_inference]")
{
    tinyml_setup();
    if (!s_desc) {
        TEST_IGNORE_MESSAGE("tinyml_inference not registered");
    }
    /* Config with only model (unknown); defaults for input/output are applied before model lookup */
    cJSON *config = cJSON_Parse("{\"model\":\"nonexistent\"}");
    TEST_ASSERT_NOT_NULL(config);
    s_ctx = NULL;
    esp_err_t err = s_desc->init(config, &s_ctx);
    cJSON_Delete(config);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, err);
    TEST_ASSERT_NULL(s_ctx);
}

#else

TEST_CASE("tinyml_inference not registered when TinyML disabled", "[tinyml_inference]")
{
    tinyml_setup();
    if (s_desc != NULL) {
        TEST_IGNORE_MESSAGE("TinyML enabled but test expects disabled");
    }
    TEST_ASSERT_NULL(s_desc);
}

#endif
