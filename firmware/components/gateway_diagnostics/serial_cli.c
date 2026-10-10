/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "serial_cli.h"
#include "battery_monitor.h"
#include "dead_letter.h"
#include "message.h"
#include "pipeline_router.h"
#include "device_registry.h"
#include "config_manager.h"
#include "crypto_store.h"
#include "wifi_prov.h"
#include "security_mgr.h"
#include "vpn_mgr.h"
#include "esp_log.h"
#include "esp_console.h"
#include "esp_wifi.h"
#include "esp_random.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
#include "driver/usb_serial_jtag.h"
#endif
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

#include "mbedtls/base64.h"

static const char *TAG = "cli";

/* Boot button GPIO for factory-reset confirmation (ESP32-C6 standard) */
#define FACTORY_RESET_GPIO  GPIO_NUM_9
#define FACTORY_RESET_HOLD_MS  3000

/* ---------------------------------------------------------------------------
 * Helpers: read sensitive input from UART without linenoise/echo
 * ------------------------------------------------------------------------- */

/* Read a line of input character-by-character.
 * If 'echo' is true, characters are printed as typed.
 * If 'mask' is true, '*' is printed for each character.
 * Returns number of characters read (excluding NUL). */
static int cli_read_line(char *buf, size_t buf_len, bool echo, bool mask)
{
    size_t pos = 0;

    /* Drain any leftover CR/LF from the command line that triggered us.
     * Without this, a trailing \n from "wifi set\r\n" would be read as
     * an immediate empty-line response to the first prompt.
     * We give up to 100ms for straggling CR/LF to arrive. */
    for (int drain = 0; drain < 10; drain++) {
        int c = getchar();
        if (c == '\n' || c == '\r') {
            continue; /* consume it */
        }
        if (c != EOF) {
            /* Got a real character — push it back by storing directly */
            buf[pos++] = (char)c;
            if (echo) putchar(c);
            else if (mask) putchar('*');
            fflush(stdout);
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    while (pos < buf_len - 1) {
        int c = getchar();
        if (c == EOF) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        if (c == '\n' || c == '\r') {
            putchar('\n');
            fflush(stdout);
            break;
        }
        if (c == '\b' || c == 127) { /* backspace / DEL */
            if (pos > 0) {
                pos--;
                if (echo || mask) {
                    printf("\b \b");
                    fflush(stdout);
                }
            }
            continue;
        }
        buf[pos++] = (char)c;
        if (echo) {
            putchar(c);
        } else if (mask) {
            putchar('*');
        }
        fflush(stdout);
    }
    buf[pos] = '\0';
    return (int)pos;
}

/* ---------------------------------------------------------------------------
 * wifi scan
 * ------------------------------------------------------------------------- */

static int cmd_wifi_scan(void)
{
    printf("Scanning for WiFi networks...\n");

    wifi_scan_config_t scan_cfg = {
        .show_hidden = false,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
        .scan_time.active.min = 100,
        .scan_time.active.max = 300,
    };

    esp_err_t err = esp_wifi_scan_start(&scan_cfg, true);
    if (err != ESP_OK) {
        printf("Scan failed: %s\n", esp_err_to_name(err));
        return 1;
    }

    uint16_t ap_count = 0;
    esp_wifi_scan_get_ap_num(&ap_count);
    if (ap_count == 0) {
        printf("No networks found.\n");
        return 0;
    }

    uint16_t max_aps = ap_count > 20 ? 20 : ap_count;
    wifi_ap_record_t *ap_records = calloc(max_aps, sizeof(wifi_ap_record_t));
    if (!ap_records) {
        printf("Out of memory\n");
        return 1;
    }

    esp_wifi_scan_get_ap_records(&max_aps, ap_records);

    printf("\n%-32s  %4s  %s\n", "SSID", "RSSI", "Auth");
    printf("%-32s  %4s  %s\n", "--------------------------------", "----", "--------");
    for (int i = 0; i < max_aps; i++) {
        const char *auth;
        switch (ap_records[i].authmode) {
            case WIFI_AUTH_OPEN:         auth = "Open";    break;
            case WIFI_AUTH_WPA_PSK:      auth = "WPA";     break;
            case WIFI_AUTH_WPA2_PSK:     auth = "WPA2";    break;
            case WIFI_AUTH_WPA3_PSK:     auth = "WPA3";    break;
            case WIFI_AUTH_WPA_WPA2_PSK: auth = "WPA/2";   break;
            case WIFI_AUTH_WPA2_WPA3_PSK:auth = "WPA2/3";  break;
            default:                     auth = "Other";   break;
        }
        printf("%-32s  %4d  %s\n", (char *)ap_records[i].ssid,
               ap_records[i].rssi, auth);
    }
    printf("\nFound %d network(s)\n", ap_count);

    free(ap_records);
    return 0;
}

/* ---------------------------------------------------------------------------
 * wifi get
 * ------------------------------------------------------------------------- */

static int cmd_wifi_get(void)
{
    char ssid[33] = {0};
    esp_err_t err = wifi_prov_get_ssid(ssid, sizeof(ssid));

    if (err == ESP_OK) {
        printf("SSID:   %s\n", ssid);
    } else {
        printf("SSID:   (not set in NVS)\n");
    }
    printf("Locked: %s\n", wifi_prov_is_locked() ? "yes" : "no");
    printf("Status: %s\n", wifi_prov_is_provisioned() ? "connected" : "disconnected");
    return 0;
}

/* ---------------------------------------------------------------------------
 * HMAC challenge/verify flow (for LOCKED state)
 * Returns true if HMAC verification passes.
 * ------------------------------------------------------------------------- */

static bool wifi_hmac_challenge(const char *ssid, const char *password)
{
    if (!security_mgr_is_available()) {
        printf("Warning: ATECC unavailable — skipping HMAC verification\n");
        return true;
    }

    /* Generate 32-byte random nonce */
    uint8_t nonce[32];
    esp_fill_random(nonce, sizeof(nonce));

    /* Display nonce as hex */
    printf("Challenge: ");
    for (int i = 0; i < 32; i++) {
        printf("%02x", nonce[i]);
    }
    printf("\n");

    /* Read HMAC response (hidden input) */
    printf("HMAC: ");
    fflush(stdout);
    char hmac_hex[65] = {0};
    cli_read_line(hmac_hex, sizeof(hmac_hex), false, false);

    if (strlen(hmac_hex) != 64) {
        printf("Error: HMAC must be 64 hex characters\n");
        return false;
    }

    /* Parse hex HMAC */
    uint8_t user_hmac[32];
    for (int i = 0; i < 32; i++) {
        unsigned int byte;
        if (sscanf(&hmac_hex[i * 2], "%2x", &byte) != 1) {
            printf("Error: invalid hex in HMAC\n");
            return false;
        }
        user_hmac[i] = (uint8_t)byte;
    }

    /* Build data = nonce || ssid || password */
    size_t ssid_len = strlen(ssid);
    size_t pass_len = strlen(password);
    size_t data_len = 32 + ssid_len + pass_len;
    uint8_t *data = malloc(data_len);
    if (!data) {
        printf("Error: out of memory\n");
        return false;
    }
    memcpy(data, nonce, 32);
    memcpy(data + 32, ssid, ssid_len);
    memcpy(data + 32 + ssid_len, password, pass_len);

    /* Verify using ATECC slot 15 */
    esp_err_t err = security_mgr_hmac_verify(ATECC_SLOT_FUTURE_AUTH,
                                              data, data_len, user_hmac);
    free(data);

    if (err != ESP_OK) {
        printf("Error: HMAC verification failed\n");
        ESP_LOGW(TAG, "WiFi credential change rejected — HMAC mismatch");
        return false;
    }

    return true;
}

/* ---------------------------------------------------------------------------
 * wifi set
 * ------------------------------------------------------------------------- */

static int cmd_wifi_set(void)
{
    bool locked = wifi_prov_is_locked();

    /* Prompt for SSID (echoed) */
    printf("SSID: ");
    fflush(stdout);
    char ssid[33] = {0};
    cli_read_line(ssid, sizeof(ssid), true, false);

    if (ssid[0] == '\0') {
        printf("Error: SSID cannot be empty\n");
        return 1;
    }

    /* Prompt for password (masked) */
    printf("Password: ");
    fflush(stdout);
    char password[65] = {0};
    cli_read_line(password, sizeof(password), false, true);

    /* If locked, require HMAC challenge */
    if (locked) {
        if (!wifi_hmac_challenge(ssid, password)) {
            memset(password, 0, sizeof(password));
            return 1;
        }
    }

    /* Store credentials */
    esp_err_t err = wifi_prov_set_credentials(ssid, password);
    memset(password, 0, sizeof(password));

    if (err != ESP_OK) {
        printf("Error: failed to save credentials: %s\n", esp_err_to_name(err));
        return 1;
    }

    printf("WiFi credentials saved. Rebooting...\n");
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
    return 0; /* unreachable */
}

/* ---------------------------------------------------------------------------
 * wifi clear
 * ------------------------------------------------------------------------- */

static int cmd_wifi_clear(void)
{
    bool locked = wifi_prov_is_locked();

    if (locked) {
        /* Need HMAC to authorize clearing — use empty SSID/password for
         * the challenge data, since we're clearing not setting. */
        char ssid[33] = {0};
        esp_err_t err = wifi_prov_get_ssid(ssid, sizeof(ssid));
        if (err != ESP_OK) {
            ssid[0] = '\0';
        }

        if (!wifi_hmac_challenge(ssid, "")) {
            return 1;
        }
    }

    esp_err_t err = wifi_prov_clear_credentials();
    if (err != ESP_OK) {
        printf("Error: %s\n", esp_err_to_name(err));
        return 1;
    }

    printf("WiFi credentials cleared.\n");
    return 0;
}

/* ---------------------------------------------------------------------------
 * wifi factory-reset
 * ------------------------------------------------------------------------- */

static int cmd_wifi_factory_reset(void)
{
    printf("Hold the BOOT button (GPIO %d) for %d seconds to confirm factory reset...\n",
           FACTORY_RESET_GPIO, FACTORY_RESET_HOLD_MS / 1000);

    /* Configure GPIO as input with pull-up (boot button is active-low) */
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << FACTORY_RESET_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io_conf);

    /* Wait for button press (low) */
    int wait_count = 0;
    while (gpio_get_level(FACTORY_RESET_GPIO) != 0) {
        vTaskDelay(pdMS_TO_TICKS(100));
        wait_count++;
        if (wait_count > 100) { /* 10 seconds timeout */
            printf("Timeout — factory reset cancelled.\n");
            return 1;
        }
    }

    /* Button pressed — verify hold duration */
    printf("Button pressed — hold for %d seconds...\n", FACTORY_RESET_HOLD_MS / 1000);
    int held_ms = 0;
    while (held_ms < FACTORY_RESET_HOLD_MS) {
        vTaskDelay(pdMS_TO_TICKS(100));
        held_ms += 100;
        if (gpio_get_level(FACTORY_RESET_GPIO) != 0) {
            printf("Button released too early — factory reset cancelled.\n");
            return 1;
        }
    }

    /* Button held long enough — reset */
    esp_err_t err = wifi_prov_clear_credentials();
    if (err != ESP_OK) {
        printf("Error: %s\n", esp_err_to_name(err));
        return 1;
    }

    printf("Factory reset complete — WiFi credentials cleared, state: UNLOCKED\n");
    return 0;
}

/* ---------------------------------------------------------------------------
 * wifi command dispatcher
 * ------------------------------------------------------------------------- */

static int cmd_wifi(int argc, char **argv)
{
    if (argc < 2) {
        printf("Usage:\n");
        printf("  wifi scan           Scan and list available networks\n");
        printf("  wifi get            Show current SSID and lock state\n");
        printf("  wifi set            Set WiFi credentials (interactive)\n");
        printf("  wifi clear          Clear WiFi credentials (interactive)\n");
        printf("  wifi factory-reset  Reset to UNLOCKED (requires button hold)\n");
        return 1;
    }

    if (strcmp(argv[1], "scan") == 0)          return cmd_wifi_scan();
    if (strcmp(argv[1], "get") == 0)           return cmd_wifi_get();
    if (strcmp(argv[1], "set") == 0)           return cmd_wifi_set();
    if (strcmp(argv[1], "clear") == 0)         return cmd_wifi_clear();
    if (strcmp(argv[1], "factory-reset") == 0) return cmd_wifi_factory_reset();

    printf("Unknown subcommand '%s'. Use: scan, get, set, clear, factory-reset\n", argv[1]);
    return 1;
}

/* ---------------------------------------------------------------------------
 * Existing commands (unchanged)
 * ------------------------------------------------------------------------- */

static int cmd_status(int argc, char **argv)
{
    printf("\n=== IoT Edge Gateway Status ===\n");
    printf("Free heap: %u bytes\n", (unsigned)esp_get_free_heap_size());
    printf("Min heap:  %u bytes\n", (unsigned)esp_get_minimum_free_heap_size());
    printf("Pool avail: %lu / %d\n", (unsigned long)msg_pool_available(), MSG_POOL_SIZE);

    msg_pool_stats_t stats;
    msg_pool_get_stats(&stats);
    printf("Pool allocs: %lu  frees: %lu  hwm: %lu\n",
           (unsigned long)stats.alloc_count,
           (unsigned long)stats.free_count,
           (unsigned long)stats.high_watermark);
    printf("Drops QoS0: %lu  QoS1: %lu  backpressure: %lu\n",
           (unsigned long)stats.drop_qos0_count,
           (unsigned long)stats.drop_qos1_count,
           (unsigned long)stats.backpressure_count);

    printf("Devices: %d\n", device_registry_count());
    printf("Pipelines: %d\n", pipeline_router_count());
    printf("DLQ entries: %d\n", dlq_count());

    return 0;
}

static int cmd_dlq_dump(int argc, char **argv)
{
    dlq_dump_serial();
    return 0;
}

static int cmd_heap(int argc, char **argv)
{
    printf("Free heap: %u bytes\n", (unsigned)esp_get_free_heap_size());
    printf("Min free:  %u bytes\n", (unsigned)esp_get_minimum_free_heap_size());
    return 0;
}

static int cmd_config(int argc, char **argv)
{
    if (argc < 2) {
        printf("Usage:\n");
        printf("  config set <json>   Save pipeline config to NVS and apply\n");
        printf("  config get          Print the current merged config\n");
        printf("  config clear        Erase user config from NVS\n");
        return 1;
    }

    if (strcmp(argv[1], "get") == 0) {
        /* Show merged config with encrypted values intact (not decrypted) */
        cJSON *display = config_manager_get_display_json();
        if (!display) {
            printf("(no config loaded)\n");
            return 0;
        }
        char *s = cJSON_PrintUnformatted(display);
        cJSON_Delete(display);
        if (s) {
            printf("%s\n", s);
            free(s);
        }
        return 0;
    }

    if (strcmp(argv[1], "clear") == 0) {
        esp_err_t err = config_manager_set_user("{}");
        if (err == ESP_OK) {
            config_manager_reload();
            cJSON *cfg = config_manager_get();
            pipeline_router_reload(cfg);
            cJSON_Delete(cfg);
            printf("User config cleared and router reloaded.\n");
        } else {
            printf("Error: %s\n", esp_err_to_name(err));
        }
        return 0;
    }

    if (strcmp(argv[1], "set") == 0) {
        if (argc < 3) {
            printf("Usage: config set <json>\n");
            return 1;
        }
        /* Join all remaining tokens (handles JSON with spaces from tokeniser) */
        size_t total = 0;
        for (int i = 2; i < argc; i++) total += strlen(argv[i]) + 1;
        char *json = malloc(total + 1);
        if (!json) { printf("Out of memory\n"); return 1; }
        json[0] = '\0';
        for (int i = 2; i < argc; i++) {
            strcat(json, argv[i]);
            if (i < argc - 1) strcat(json, " ");
        }

        cJSON *parsed = cJSON_Parse(json);
        if (!parsed) {
            printf("Error: invalid JSON\n");
            free(json);
            return 1;
        }
        cJSON_Delete(parsed);

        esp_err_t err = config_manager_set_user(json);
        free(json);
        if (err != ESP_OK) {
            printf("Error saving config: %s\n", esp_err_to_name(err));
            return 1;
        }
        config_manager_reload();
        cJSON *cfg = config_manager_get();
        err = pipeline_router_reload(cfg);
        cJSON_Delete(cfg);
        if (err == ESP_OK) {
            printf("Config saved and pipeline router reloaded.\n");
        } else {
            printf("Config saved but router reload failed: %s\n", esp_err_to_name(err));
        }
        return 0;
    }

    printf("Unknown subcommand '%s'. Use: set, get, clear\n", argv[1]);
    return 1;
}

static int cmd_crypto(int argc, char **argv)
{
    if (argc < 2) {
        printf("Usage:\n");
        printf("  crypto status              Show crypto subsystem status\n");
        printf("  crypto encrypt <base64>    Encrypt base64-encoded plaintext\n");
        printf("  crypto migrate             Migrate $enc:v1: → $enc:v1b: (slot 1→13)\n");
        printf("  crypto rotate              Rotate v2 AES key (slot 6↔7)\n");
        return 1;
    }

    if (strcmp(argv[1], "status") == 0) {
        bool avail = crypto_store_is_available();
        crypto_store_mode_t mode = crypto_store_get_mode();
        const char *mode_str = "none";
        switch (mode) {
            case CRYPTO_MODE_DEV:      mode_str = "dev (INSECURE)"; break;
            case CRYPTO_MODE_HMAC_KDF: mode_str = "hmac-kdf (v1b, slot 13)"; break;
            case CRYPTO_MODE_HW_AES:   mode_str = "hw-aes (v2)";   break;
            default: break;
        }
        printf("available: %s\n", avail ? "yes" : "no");
        printf("mode: %s\n", mode_str);
        if (mode == CRYPTO_MODE_HW_AES) {
            printf("active_aes_slot: %d\n", crypto_store_active_aes_slot());
        }
        return 0;
    }

    if (strcmp(argv[1], "encrypt") == 0) {
        if (argc < 3) {
            printf("Usage: crypto encrypt <base64_plaintext>\n");
            return 1;
        }
        if (!crypto_store_is_available()) {
            printf("Error: crypto not available\n");
            return 1;
        }

        /* Base64-decode the input to get the plaintext */
        const char *b64_input = argv[2];
        size_t b64_len = strlen(b64_input);
        size_t pt_buf_len = (b64_len / 4) * 3 + 4;
        unsigned char *pt_buf = malloc(pt_buf_len);
        if (!pt_buf) {
            printf("Error: out of memory\n");
            return 1;
        }

        size_t pt_len = 0;
        int ret = mbedtls_base64_decode(pt_buf, pt_buf_len, &pt_len,
                                        (const unsigned char *)b64_input,
                                        b64_len);
        if (ret != 0) {
            printf("Error: invalid base64 input\n");
            free(pt_buf);
            return 1;
        }

        /* NUL-terminate the plaintext for crypto_store_encrypt */
        pt_buf[pt_len] = '\0';

        size_t enc_buf_len = CRYPTO_STORE_MAX_ENC_LEN(pt_len);
        char *enc_buf = malloc(enc_buf_len);
        if (!enc_buf) {
            printf("Error: out of memory\n");
            free(pt_buf);
            return 1;
        }

        size_t out_len = 0;
        esp_err_t err = crypto_store_encrypt((const char *)pt_buf, enc_buf,
                                             enc_buf_len, &out_len);
        free(pt_buf);
        if (err != ESP_OK) {
            printf("Error: %s\n", esp_err_to_name(err));
            free(enc_buf);
            return 1;
        }

        printf("%s\n", enc_buf);
        free(enc_buf);
        return 0;
    }

    if (strcmp(argv[1], "migrate") == 0) {
        if (!crypto_store_is_available()) {
            printf("Error: crypto not available\n");
            return 1;
        }
        /* Re-read the display config (encrypted values intact) and migrate */
        cJSON *display = config_manager_get_display_json();
        if (!display) {
            printf("Error: no config loaded\n");
            return 1;
        }
        esp_err_t err = crypto_store_migrate_v1(display);
        if (err == ESP_OK) {
            char *json = cJSON_PrintUnformatted(display);
            if (json) {
                /* Write back the migrated config to user NVS */
                err = config_manager_set_user(json);
                cJSON_free(json);
            }
            if (err == ESP_OK) {
                config_manager_reload();
                printf("Migration complete: v1 → v1b (slot 1 → slot 13)\n");
            } else {
                printf("Error writing migrated config: %s\n", esp_err_to_name(err));
            }
        } else {
            printf("Migration failed: %s\n", esp_err_to_name(err));
        }
        cJSON_Delete(display);
        return (err == ESP_OK) ? 0 : 1;
    }

    if (strcmp(argv[1], "rotate") == 0) {
        if (!crypto_store_is_available()) {
            printf("Error: crypto not available\n");
            return 1;
        }
        if (crypto_store_get_mode() != CRYPTO_MODE_HW_AES) {
            printf("Error: rotate requires HW_AES mode\n");
            return 1;
        }
        cJSON *display = config_manager_get_display_json();
        if (!display) {
            printf("Error: no config loaded\n");
            return 1;
        }
        uint8_t old_slot = crypto_store_active_aes_slot();
        esp_err_t err = crypto_store_rotate(display);
        if (err == ESP_OK) {
            char *json = cJSON_PrintUnformatted(display);
            if (json) {
                err = config_manager_set_user(json);
                cJSON_free(json);
            }
            if (err == ESP_OK) {
                config_manager_reload();
                printf("Rotation complete: slot %d → slot %d\n",
                       old_slot, crypto_store_active_aes_slot());
            } else {
                printf("Error writing rotated config: %s\n", esp_err_to_name(err));
            }
        } else {
            printf("Rotation failed: %s\n", esp_err_to_name(err));
        }
        cJSON_Delete(display);
        return (err == ESP_OK) ? 0 : 1;
    }

    printf("Unknown subcommand '%s'. Use: status, encrypt, migrate, rotate\n", argv[1]);
    return 1;
}

/* ---------------------------------------------------------------------------
 * vpn command dispatcher
 * ------------------------------------------------------------------------- */

#ifdef CONFIG_GATEWAY_VPN_ENABLED
static int cmd_vpn(int argc, char **argv)
{
    if (argc < 2) {
        printf("Usage:\n");
        printf("  vpn status   Show VPN state and tunnel info\n");
        printf("  vpn start    Manually start VPN tunnel\n");
        printf("  vpn stop     Manually stop VPN tunnel\n");
        return 1;
    }

    if (strcmp(argv[1], "status") == 0) {
        vpn_state_t state = vpn_mgr_get_state();
        const char *state_str;
        switch (state) {
            case VPN_STATE_DISABLED:     state_str = "disabled";     break;
            case VPN_STATE_WAITING_WIFI: state_str = "waiting_wifi"; break;
            case VPN_STATE_CONNECTING:   state_str = "connecting";   break;
            case VPN_STATE_CONNECTED:    state_str = "connected";    break;
            case VPN_STATE_ERROR:        state_str = "error";        break;
            default:                     state_str = "unknown";      break;
        }
        printf("state: %s\n", state_str);
        printf("configured: %s\n", vpn_mgr_is_configured() ? "yes" : "no");

        const char *ip = vpn_mgr_get_tunnel_ip();
        if (ip) {
            printf("tunnel_ip: %s\n", ip);
        }

        const char *ep = vpn_mgr_get_peer_endpoint();
        if (ep) {
            printf("peer: %s\n", ep);
        }
        return 0;
    }

    if (strcmp(argv[1], "start") == 0) {
        if (!vpn_mgr_is_configured()) {
            printf("Error: no VPN configured\n");
            return 1;
        }
        if (vpn_mgr_is_connected()) {
            printf("VPN already connected\n");
            return 0;
        }
        esp_err_t err = vpn_mgr_start();
        if (err != ESP_OK) {
            printf("Error: %s\n", esp_err_to_name(err));
            return 1;
        }
        printf("VPN start initiated\n");
        return 0;
    }

    if (strcmp(argv[1], "stop") == 0) {
        esp_err_t err = vpn_mgr_stop();
        if (err != ESP_OK) {
            printf("Error: %s\n", esp_err_to_name(err));
            return 1;
        }
        printf("VPN stopped\n");
        return 0;
    }

    printf("Unknown subcommand '%s'. Use: status, start, stop\n", argv[1]);
    return 1;
}
#endif /* CONFIG_GATEWAY_VPN_ENABLED */

/* ---------------------------------------------------------------------------
 * battery command
 * ------------------------------------------------------------------------- */

static int cmd_battery(int argc, char **argv)
{
    if (!battery_monitor_is_available()) {
        printf("Battery monitor not available (MAX17048 not detected)\n");
        return 1;
    }

    battery_data_t bat;
    esp_err_t err = battery_monitor_read(&bat);
    if (err != ESP_OK) {
        printf("Read failed: %s\n", esp_err_to_name(err));
        return 1;
    }

    /* CRATE: 1 LSB = 0.208 %/hr; scale to 0.1%/hr units for display */
    int32_t crate_tenth = (int32_t)bat.crate_raw * 208 / 1000;

    printf("voltage:   %lu mV\n", (unsigned long)bat.voltage_mv);
    printf("soc:       %u.%u%%\n", bat.soc_pct, bat.soc_frac_256 * 10 / 256);
    printf("crate:     %s%ld.%ld %%/hr (%s)\n",
           crate_tenth < 0 ? "-" : "",
           (long)(crate_tenth < 0 ? -crate_tenth : crate_tenth) / 10,
           (long)(crate_tenth < 0 ? -crate_tenth : crate_tenth) % 10,
           bat.crate_raw > 0 ? "charging" : bat.crate_raw < 0 ? "discharging" : "idle");
    printf("version:   0x%04X\n", battery_monitor_get_version());
    return 0;
}

esp_err_t serial_cli_init(void)
{
    esp_console_repl_t *repl = NULL;
    esp_console_repl_config_t repl_config = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
    repl_config.prompt = "gw> ";

    const esp_console_cmd_t cmds[] = {
        {
            .command = "status",
            .help = "Show gateway status",
            .func = &cmd_status,
        },
        {
            .command = "dlq",
            .help = "Dump dead-letter queue",
            .func = &cmd_dlq_dump,
        },
        {
            .command = "heap",
            .help = "Show heap statistics",
            .func = &cmd_heap,
        },
        {
            .command = "config",
            .help = "config set <json> | config get | config clear",
            .func = &cmd_config,
        },
        {
            .command = "crypto",
            .help = "crypto status | encrypt | migrate | rotate",
            .func = &cmd_crypto,
        },
        {
            .command = "wifi",
            .help = "wifi scan | get | set | clear | factory-reset",
            .func = &cmd_wifi,
        },
        {
            .command = "battery",
            .help = "Show battery voltage, SOC, and charge rate",
            .func = &cmd_battery,
        },
#ifdef CONFIG_GATEWAY_VPN_ENABLED
        {
            .command = "vpn",
            .help = "vpn status | start | stop",
            .func = &cmd_vpn,
        },
#endif
    };

    for (int i = 0; i < (int)(sizeof(cmds) / sizeof(cmds[0])); i++) {
        esp_err_t err = esp_console_cmd_register(&cmds[i]);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Failed to register command '%s'", cmds[i].command);
        }
    }

#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
    /* When no USB host is connected (e.g. wall-charger power), read() on the
     * USB-JTAG fd returns -1 immediately.  linenoise then returns NULL with no
     * delay, putting the REPL task (priority 2) into a tight busy-loop that
     * starves the main task (priority 1) and prevents the boot from completing.
     * Skip the REPL entirely when headless; it can be enabled by rebooting
     * with a USB host attached. */
    if (!usb_serial_jtag_is_connected()) {
        ESP_LOGW(TAG, "No USB host detected — CLI skipped (headless mode)");
        return ESP_OK;
    }
    esp_console_dev_usb_serial_jtag_config_t hw_config =
        ESP_CONSOLE_DEV_USB_SERIAL_JTAG_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_console_new_repl_usb_serial_jtag(&hw_config, &repl_config, &repl));
#else
    esp_console_dev_uart_config_t hw_config = ESP_CONSOLE_DEV_UART_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_console_new_repl_uart(&hw_config, &repl_config, &repl));
#endif

    ESP_ERROR_CHECK(esp_console_start_repl(repl));

    ESP_LOGI(TAG, "Serial CLI started");
    return ESP_OK;
}

void serial_cli_stop(void)
{
}
