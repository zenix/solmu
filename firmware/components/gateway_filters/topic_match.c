/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "module_registry.h"
#include "message.h"
#include "esp_log.h"
#include "cJSON.h"
#include <string.h>
#include <stdbool.h>

static const char *TAG = "topic_match";

typedef struct {
    char pattern[64];
    bool invert;  /* true = reject matching, false = accept matching */
} topic_match_ctx_t;

/*
 * Simple MQTT-style wildcard match:
 *   + matches one level
 *   # matches everything remaining (must be last)
 */
static bool mqtt_topic_match(const char *pattern, const char *topic)
{
    while (*pattern && *topic) {
        if (*pattern == '#') return true;

        if (*pattern == '+') {
            /* Skip one topic level in subject */
            while (*topic && *topic != '/') topic++;
            pattern++;
            if (*pattern == '/') pattern++;
            if (*topic == '/') topic++;
            continue;
        }

        if (*pattern != *topic) return false;
        pattern++;
        topic++;
    }

    if (*pattern == '#') return true;
    return (*pattern == '\0' && *topic == '\0');
}

static esp_err_t topic_match_init(const cJSON *config, void **ctx)
{
    topic_match_ctx_t *c = calloc(1, sizeof(topic_match_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *j;
    j = cJSON_GetObjectItem(config, "pattern");
    if (cJSON_IsString(j)) strlcpy(c->pattern, j->valuestring, sizeof(c->pattern));

    j = cJSON_GetObjectItem(config, "invert");
    c->invert = cJSON_IsTrue(j);

    ESP_LOGI(TAG, "topic_match: pattern='%s' invert=%d", c->pattern, c->invert);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t topic_match_process(void *ctx, message_envelope_t *msg)
{
    topic_match_ctx_t *c = (topic_match_ctx_t *)ctx;

    bool matched = mqtt_topic_match(c->pattern, msg->topic);

    if (c->invert) matched = !matched;

    if (matched) {
        return ESP_OK;
    }

    ESP_LOGD(TAG, "Topic '%s' rejected by pattern '%s'", msg->topic, c->pattern);
    return ESP_ERR_NOT_FOUND;
}

static void topic_match_stop(void *ctx) { free(ctx); }

const module_descriptor_t topic_match_descriptor = {
    .name    = "topic_match",
    .type    = MODULE_FILTER,
    .init    = topic_match_init,
    .process = topic_match_process,
    .stop    = topic_match_stop,
};

