/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "esp_err.h"
#include "cJSON.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef CONFIG_GATEWAY_VPN_ENABLED

/**
 * @file vpn_mgr.h
 * @brief WireGuard VPN tunnel manager for the IoT Edge Gateway.
 *
 * Manages a single WireGuard tunnel as a virtual esp_netif interface.
 * Traffic matching the peer's AllowedIPs is transparently routed through
 * the tunnel — existing egress modules require no changes.
 *
 * Configuration is read from the top-level "wireguard" object in the
 * device config JSON.  Private keys are decrypted via crypto_store.
 */

typedef enum {
    VPN_STATE_DISABLED,      /**< No "wireguard" config or enabled=false */
    VPN_STATE_WAITING_WIFI,  /**< Waiting for WiFi IP before handshake   */
    VPN_STATE_CONNECTING,    /**< WireGuard handshake in progress         */
    VPN_STATE_CONNECTED,     /**< Tunnel active, traffic flowing          */
    VPN_STATE_ERROR,         /**< Fatal error (bad config, auth failure)  */
} vpn_state_t;

/**
 * Initialise VPN from config JSON.
 * Parses the "wireguard" section, decrypts keys via crypto_store.
 * If no "wireguard" key exists or enabled=false, sets state to
 * VPN_STATE_DISABLED and returns ESP_OK.
 *
 * Call after config_manager_init() and crypto_store_init().
 */
esp_err_t vpn_mgr_init(const cJSON *config);

/**
 * Start the VPN tunnel.
 * Spawns a background task that waits for WiFi, then initiates the
 * WireGuard handshake.  Returns immediately.
 */
esp_err_t vpn_mgr_start(void);

/**
 * Block until VPN reaches CONNECTED state or timeout expires.
 * Returns ESP_OK if connected, ESP_ERR_TIMEOUT otherwise.
 * If VPN is DISABLED, returns ESP_OK immediately (no tunnel needed).
 */
esp_err_t vpn_mgr_wait_connected(uint32_t timeout_sec);

/**
 * Stop the VPN tunnel, tear down the netif, zero keys in memory.
 */
esp_err_t vpn_mgr_stop(void);

/**
 * Query current VPN state.
 */
vpn_state_t vpn_mgr_get_state(void);

/**
 * Check if VPN is configured (wireguard section exists and enabled).
 */
bool vpn_mgr_is_configured(void);

/**
 * Check if VPN tunnel is active and passing traffic.
 */
bool vpn_mgr_is_connected(void);

/**
 * Reload VPN config (called during config OTA hot-reload).
 * If the wireguard section changed, stops and restarts the tunnel.
 * If unchanged, VPN stays up.
 */
esp_err_t vpn_mgr_reload(const cJSON *new_config);

/**
 * Return the tunnel IP address string (e.g. "10.0.0.2"), or NULL
 * if VPN is not connected.  Pointer is valid until vpn_mgr_stop().
 */
const char *vpn_mgr_get_tunnel_ip(void);

/**
 * Return the peer endpoint string (e.g. "vpn.example.com:51820"),
 * or NULL if not configured.
 */
const char *vpn_mgr_get_peer_endpoint(void);

#else /* !CONFIG_GATEWAY_VPN_ENABLED */

/* Stub API when VPN is compiled out */
static inline esp_err_t   vpn_mgr_init(const cJSON *c)          { (void)c; return ESP_OK; }
static inline esp_err_t   vpn_mgr_start(void)                   { return ESP_OK; }
static inline esp_err_t   vpn_mgr_wait_connected(uint32_t t)    { (void)t; return ESP_OK; }
static inline esp_err_t   vpn_mgr_stop(void)                    { return ESP_OK; }
static inline vpn_state_t vpn_mgr_get_state(void)               { return 0; /* DISABLED */ }
static inline bool        vpn_mgr_is_configured(void)            { return false; }
static inline bool        vpn_mgr_is_connected(void)             { return false; }
static inline esp_err_t   vpn_mgr_reload(const cJSON *c)        { (void)c; return ESP_OK; }
static inline const char *vpn_mgr_get_tunnel_ip(void)           { return NULL; }
static inline const char *vpn_mgr_get_peer_endpoint(void)       { return NULL; }

#endif /* CONFIG_GATEWAY_VPN_ENABLED */
