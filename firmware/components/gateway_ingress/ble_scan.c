/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * ble_scan.c -- BLE scan ingress module (NimBLE, observer-only).
 *
 * Passively scans for BLE advertisements, extracts manufacturer-specific
 * data, dispatches to pluggable decoders (e.g. RuuviTag DF5), and
 * queues decoded JSON payloads as message envelopes.
 *
 * Single-instance: one BLE radio = one ble_scan instance max.
 */

#include "module_registry.h"
#include "message.h"
#include "ble_decoders.h"
#include "device_registry.h"
#include "esp_log.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/ble_gap.h"
#include "host/ble_hs_adv.h"

#include <string.h>
#include <stdio.h>

static const char *TAG = "ble_scan";

/* ------------------------------------------------------------------ */
/* Configuration limits                                                */
/* ------------------------------------------------------------------ */

#ifdef CONFIG_BLE_SCAN_MAX_DEVICES
#define BLE_SCAN_MAX_DEVICES CONFIG_BLE_SCAN_MAX_DEVICES
#else
#define BLE_SCAN_MAX_DEVICES 16
#endif

#define BLE_SCAN_MAX_MFR_IDS 8

/* ------------------------------------------------------------------ */
/* MAC→device_id mapping                                               */
/* ------------------------------------------------------------------ */

typedef struct {
    uint8_t  mac[6];       /* BLE address bytes (as printed: MSB first) */
    char     device_id[32];
} ble_device_map_t;

/* ------------------------------------------------------------------ */
/* Module context                                                      */
/* ------------------------------------------------------------------ */

typedef struct {
    QueueHandle_t       out_queue;
    char                pipeline_id[16];

    /* Scan parameters */
    uint16_t            scan_interval;     /* In 0.625 ms units */
    uint16_t            scan_window;       /* In 0.625 ms units */
    int32_t             scan_duration_ms;  /* 0 = forever */
    bool                active_scan;
    bool                filter_duplicates;
    int8_t              min_rssi;          /* 0 = disabled */

    /* Manufacturer ID filter */
    uint16_t            mfr_ids[BLE_SCAN_MAX_MFR_IDS];
    int                 mfr_id_count;      /* 0 = accept all */

    /* Device mappings */
    ble_device_map_t    devices[BLE_SCAN_MAX_DEVICES];
    int                 device_count;

    bool                started;
} ble_scan_ctx_t;

/* Single instance — NimBLE GAP callback has no user-data pointer */
static ble_scan_ctx_t *s_ble_ctx = NULL;

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

/**
 * Parse "AA:BB:CC:DD:EE:FF" → 6-byte array (MSB first, matching print order).
 */
static bool parse_mac(const char *str, uint8_t out[6])
{
    if (!str) return false;
    unsigned int b[6];
    if (sscanf(str, "%02x:%02x:%02x:%02x:%02x:%02x",
               &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) != 6) {
        /* Try uppercase */
        if (sscanf(str, "%02X:%02X:%02X:%02X:%02X:%02X",
                   &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) != 6) {
            return false;
        }
    }
    for (int i = 0; i < 6; i++) out[i] = (uint8_t)b[i];
    return true;
}

/**
 * Format BLE address to "AA:BB:CC:DD:EE:FF" string.
 * NimBLE stores MAC in little-endian (val[0] = LSB), so we reverse.
 */
static void format_mac(const uint8_t val[6], char *out, size_t out_size)
{
    snprintf(out, out_size, "%02X:%02X:%02X:%02X:%02X:%02X",
             val[5], val[4], val[3], val[2], val[1], val[0]);
}

/**
 * Look up a MAC address in the device map.
 * mac_str is in "AA:BB:CC:DD:EE:FF" format (already reversed from NimBLE).
 */
static const ble_device_map_t *find_device(const ble_scan_ctx_t *ctx,
                                           const char *mac_str)
{
    /* Compare parsed MAC bytes for reliability */
    uint8_t mac[6];
    if (!parse_mac(mac_str, mac)) return NULL;

    for (int i = 0; i < ctx->device_count; i++) {
        if (memcmp(ctx->devices[i].mac, mac, 6) == 0) {
            return &ctx->devices[i];
        }
    }
    return NULL;
}

/**
 * Check if a manufacturer ID passes the filter.
 */
static bool mfr_id_accepted(const ble_scan_ctx_t *ctx, uint16_t mfr_id)
{
    if (ctx->mfr_id_count == 0) return true; /* No filter = accept all */
    for (int i = 0; i < ctx->mfr_id_count; i++) {
        if (ctx->mfr_ids[i] == mfr_id) return true;
    }
    return false;
}

/* ------------------------------------------------------------------ */
/* GAP discovery callback                                              */
/* ------------------------------------------------------------------ */

static int ble_gap_event_cb(struct ble_gap_event *event, void *arg)
{
    ble_scan_ctx_t *ctx = s_ble_ctx;
    if (!ctx || !ctx->out_queue) return 0;

    switch (event->type) {
    case BLE_GAP_EVENT_DISC: {
        const struct ble_gap_disc_desc *disc = &event->disc;

        /* RSSI filter */
        if (ctx->min_rssi != 0 && disc->rssi < ctx->min_rssi) {
            return 0;
        }

        /* Parse advertisement fields */
        struct ble_hs_adv_fields fields;
        int rc = ble_hs_adv_parse_fields(&fields, disc->data,
                                          disc->length_data);
        if (rc != 0 || !fields.mfg_data || fields.mfg_data_len < 2) {
            return 0; /* No manufacturer data */
        }

        /* Extract manufacturer ID (little-endian in adv data) */
        uint16_t mfr_id = (uint16_t)(fields.mfg_data[0] |
                                     (fields.mfg_data[1] << 8));

        if (!mfr_id_accepted(ctx, mfr_id)) {
            return 0;
        }

        /* Decode manufacturer payload */
        const uint8_t *mfr_payload = fields.mfg_data + 2;
        uint8_t mfr_payload_len = fields.mfg_data_len - 2;

        char json_buf[MSG_PAYLOAD_MAX];
        int json_len = ble_decoder_decode(mfr_id,
                                          mfr_payload, mfr_payload_len,
                                          disc->rssi,
                                          json_buf, sizeof(json_buf));
        if (json_len <= 0) {
            return 0; /* No decoder or decode error */
        }

        /* Format MAC address */
        char mac_str[18];
        format_mac(disc->addr.val, mac_str, sizeof(mac_str));

        /* Resolve device_id */
        const ble_device_map_t *dev = find_device(ctx, mac_str);
        const char *device_id = dev ? dev->device_id : mac_str;
        uint8_t dev_flags = dev ? DEV_FLAG_KNOWN_DEVICE : 0;

        /* Inject device_id into JSON payload (before closing brace) */
        if (json_len > 1 && json_buf[json_len - 1] == '}') {
            int extra = snprintf(json_buf + json_len - 1,
                                 sizeof(json_buf) - (json_len - 1),
                                 ",\"device_id\":\"%s\"}", device_id);
            if (extra > 0) json_len = json_len - 1 + extra;
        }

        /* Allocate message envelope */
        message_envelope_t *msg = msg_pool_alloc(0);
        if (!msg) {
            ESP_LOGW(TAG, "Pool exhausted, dropping BLE message");
            return 0;
        }

        /* Populate envelope */
        memcpy(msg->payload, json_buf,
               json_len < MSG_PAYLOAD_MAX ? json_len : MSG_PAYLOAD_MAX);
        msg->payload_len = (uint16_t)(json_len < MSG_PAYLOAD_MAX
                                      ? json_len : MSG_PAYLOAD_MAX);

        strncpy(msg->source_id, "ble_scan", sizeof(msg->source_id) - 1);
        strncpy(msg->pipeline_id, ctx->pipeline_id,
                sizeof(msg->pipeline_id) - 1);
        strncpy(msg->device_id, device_id, sizeof(msg->device_id) - 1);
        msg->device_flags = dev_flags;
        snprintf(msg->topic, sizeof(msg->topic), "ble/%s", device_id);

        if (dev) {
            device_registry_update_seen(dev->device_id);
        }

        if (xQueueSend(ctx->out_queue, &msg, 0) != pdTRUE) {
            msg_pool_free(msg);
        }
        break;
    }

    case BLE_GAP_EVENT_DISC_COMPLETE:
        ESP_LOGI(TAG, "Discovery complete (reason=%d)",
                 event->disc_complete.reason);
        /* If scanning forever, restart */
        if (ctx->scan_duration_ms == 0 && ctx->started) {
            struct ble_gap_disc_params disc_params = {
                .itvl    = ctx->scan_interval,
                .window  = ctx->scan_window,
                .passive = !ctx->active_scan,
            };
            ble_gap_disc(BLE_OWN_ADDR_PUBLIC, BLE_HS_FOREVER,
                         &disc_params, ble_gap_event_cb, NULL);
        }
        break;

    default:
        break;
    }

    return 0;
}

/* ------------------------------------------------------------------ */
/* NimBLE host sync callback — start scanning once stack is ready      */
/* ------------------------------------------------------------------ */

static void ble_on_sync(void)
{
    ble_scan_ctx_t *ctx = s_ble_ctx;
    if (!ctx) return;

    struct ble_gap_disc_params disc_params = {
        .itvl           = ctx->scan_interval,
        .window         = ctx->scan_window,
        .filter_policy  = 0,
        .limited        = 0,
        .passive        = !ctx->active_scan,
    };

    int32_t duration = ctx->scan_duration_ms == 0
                       ? BLE_HS_FOREVER
                       : ctx->scan_duration_ms;

    int rc = ble_gap_disc(BLE_OWN_ADDR_PUBLIC, duration,
                          &disc_params, ble_gap_event_cb, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gap_disc failed: %d", rc);
    } else {
        ESP_LOGI(TAG, "[SYSTEST] ble_scan started "
                 "(interval=%u window=%u passive=%d rssi>=%d)",
                 ctx->scan_interval, ctx->scan_window,
                 !ctx->active_scan, ctx->min_rssi);
    }
}

static void ble_on_reset(int reason)
{
    ESP_LOGW(TAG, "NimBLE host reset, reason=%d", reason);
}

/* NimBLE host task — runs the NimBLE event loop */
static void ble_host_task(void *param)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

/* ------------------------------------------------------------------ */
/* Module interface: init                                              */
/* ------------------------------------------------------------------ */

static esp_err_t ble_scan_init(const cJSON *config, void **ctx)
{
    if (s_ble_ctx) {
        ESP_LOGE(TAG, "Only one ble_scan instance is supported");
        return ESP_ERR_INVALID_STATE;
    }

    ble_scan_ctx_t *c = calloc(1, sizeof(ble_scan_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *j;

    /* Scan parameters with defaults */
    j = cJSON_GetObjectItem(config, "scan_interval_ms");
    uint32_t interval_ms = cJSON_IsNumber(j) ? (uint32_t)j->valueint : 100;

    j = cJSON_GetObjectItem(config, "scan_window_ms");
    uint32_t window_ms = cJSON_IsNumber(j) ? (uint32_t)j->valueint : 50;

    /* Convert ms → 0.625 ms units */
    c->scan_interval = (uint16_t)(interval_ms * 1000 / 625);
    c->scan_window   = (uint16_t)(window_ms * 1000 / 625);

    if (c->scan_window > c->scan_interval) {
        c->scan_window = c->scan_interval;
    }

    j = cJSON_GetObjectItem(config, "scan_duration_ms");
    c->scan_duration_ms = cJSON_IsNumber(j) ? j->valueint : 0;

    j = cJSON_GetObjectItem(config, "active_scan");
    c->active_scan = cJSON_IsBool(j) ? cJSON_IsTrue(j) : false;

    j = cJSON_GetObjectItem(config, "filter_duplicates");
    c->filter_duplicates = cJSON_IsBool(j) ? cJSON_IsTrue(j) : true;

    j = cJSON_GetObjectItem(config, "min_rssi");
    c->min_rssi = cJSON_IsNumber(j) ? (int8_t)j->valueint : 0;

    /* Manufacturer ID filter */
    j = cJSON_GetObjectItem(config, "manufacturer_ids");
    if (cJSON_IsArray(j)) {
        const cJSON *item;
        cJSON_ArrayForEach(item, j) {
            if (cJSON_IsNumber(item) && c->mfr_id_count < BLE_SCAN_MAX_MFR_IDS) {
                c->mfr_ids[c->mfr_id_count++] = (uint16_t)item->valueint;
            }
        }
    }

    /* Device MAC→device_id mappings */
    j = cJSON_GetObjectItem(config, "devices");
    if (cJSON_IsArray(j) && cJSON_GetArraySize(j) > 0) {
        ESP_LOGW(TAG, "ble_scan.config.devices is deprecated — "
                 "use devices[].hw_addr in the device registry instead");
        const cJSON *item;
        cJSON_ArrayForEach(item, j) {
            if (c->device_count >= BLE_SCAN_MAX_DEVICES) break;

            const cJSON *mac_j = cJSON_GetObjectItem(item, "mac");
            const cJSON *did_j = cJSON_GetObjectItem(item, "device_id");
            if (!cJSON_IsString(mac_j) || !cJSON_IsString(did_j)) continue;

            ble_device_map_t *d = &c->devices[c->device_count];
            if (!parse_mac(mac_j->valuestring, d->mac)) {
                ESP_LOGW(TAG, "Invalid MAC: %s", mac_j->valuestring);
                continue;
            }
            strncpy(d->device_id, did_j->valuestring,
                    sizeof(d->device_id) - 1);
            c->device_count++;
        }
    }

    /* If no inline devices, populate from device registry hw_addr entries */
    if (c->device_count == 0) {
        int reg_count = 0;
        const device_entry_t *reg_devs = device_registry_get_all(&reg_count);
        for (int i = 0; i < reg_count && c->device_count < BLE_SCAN_MAX_DEVICES; i++) {
            if (reg_devs[i].hw_addr[0] == '\0') continue;

            ble_device_map_t *d = &c->devices[c->device_count];
            if (!parse_mac(reg_devs[i].hw_addr, d->mac)) {
                ESP_LOGW(TAG, "Invalid hw_addr on device '%s': %s",
                         reg_devs[i].id, reg_devs[i].hw_addr);
                continue;
            }
            strncpy(d->device_id, reg_devs[i].id, sizeof(d->device_id) - 1);
            c->device_count++;
            ESP_LOGI(TAG, "Device '%s' hw_addr=%s (from registry)",
                     reg_devs[i].id, reg_devs[i].hw_addr);
        }
    }

    ESP_LOGI(TAG, "ble_scan: interval=%ums window=%ums passive=%d "
             "rssi>=%d mfr_ids=%d devices=%d",
             interval_ms, window_ms, !c->active_scan,
             c->min_rssi, c->mfr_id_count, c->device_count);

    /* Claim singleton at init time so a second init is rejected */
    s_ble_ctx = c;
    *ctx = c;
    return ESP_OK;
}

/* ------------------------------------------------------------------ */
/* Module interface: start                                             */
/* ------------------------------------------------------------------ */

static esp_err_t ble_scan_start(void *ctx, QueueHandle_t out_queue)
{
    ble_scan_ctx_t *c = (ble_scan_ctx_t *)ctx;
    c->out_queue = out_queue;

    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed: %s", esp_err_to_name(err));
        s_ble_ctx = NULL;
        return err;
    }

    /* Configure host callbacks */
    ble_hs_cfg.sync_cb  = ble_on_sync;
    ble_hs_cfg.reset_cb = ble_on_reset;

    /* Start NimBLE host task */
    nimble_port_freertos_init(ble_host_task);

    c->started = true;
    return ESP_OK;
}

/* ------------------------------------------------------------------ */
/* Module interface: stop                                              */
/* ------------------------------------------------------------------ */

static void ble_scan_stop(void *ctx)
{
    ble_scan_ctx_t *c = (ble_scan_ctx_t *)ctx;
    if (!c) return;

    if (c->started) {
        c->started = false;

        /* Clear the global pointer first so any in-flight GAP callback
         * sees NULL and returns immediately, preventing use-after-free. */
        s_ble_ctx = NULL;

        /* Cancel any active discovery */
        if (ble_gap_disc_active()) {
            ble_gap_disc_cancel();
        }

        /* Shut down NimBLE — blocks until the host task exits,
         * guaranteeing no further callbacks after this returns. */
        int rc = nimble_port_stop();
        if (rc == 0) {
            nimble_port_deinit();
        }

        ESP_LOGI(TAG, "ble_scan stopped");
    } else {
        s_ble_ctx = NULL;
    }

    free(c);
}

/* ------------------------------------------------------------------ */
/* Module descriptor                                                   */
/* ------------------------------------------------------------------ */

const module_descriptor_t ble_scan_descriptor = {
    .name  = "ble_scan",
    .type  = MODULE_INGRESS,
    .init  = ble_scan_init,
    .start = ble_scan_start,
    .stop  = ble_scan_stop,
};
