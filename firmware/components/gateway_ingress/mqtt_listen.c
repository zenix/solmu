/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * mqtt_listen ingress module
 *
 * Runs a minimal receive-only MQTT broker on a configurable TCP port.
 * Accepts MQTT 5.0 and MQTT 3.1.1 clients. Inbound PUBLISH packets are
 * forwarded into the gateway pipeline as message envelopes.
 *
 * One client is served at a time (sequential accept loop, same approach as
 * tcp_listen). Supported packet types:
 *   CONNECT / CONNACK — session setup, optional device auth
 *   AUTH              — MQTT 5.0 Enhanced Authentication (SCRAM-like challenge)
 *   PUBLISH           — forwarded to pipeline queue
 *   PUBACK            — sent for QoS 1 publishes
 *   PINGREQ/PINGRESP  — keepalive
 *   DISCONNECT        — clean close
 */

#include "module_registry.h"
#include "message.h"
#include "device_registry.h"
#include "ingress_auth.h"
#include "dead_letter.h"
#include "security_mgr.h"
#include "esp_log.h"
#include "esp_random.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "cJSON.h"
#include "mbedtls/sha256.h"
#include "mbedtls/constant_time.h"
#include "mbedtls/platform_util.h"
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

static const char *TAG = "mqtt_listen";

/* ------------------------------------------------------------------ */
/* MQTT packet type constants                                          */
/* ------------------------------------------------------------------ */
#define MQTT_PKT_CONNECT    0x10
#define MQTT_PKT_CONNACK    0x20
#define MQTT_PKT_PUBLISH    0x30
#define MQTT_PKT_PUBACK     0x40
#define MQTT_PKT_PINGREQ    0xC0
#define MQTT_PKT_PINGRESP   0xD0
#define MQTT_PKT_DISCONNECT 0xE0
#define MQTT_PKT_AUTH       0xF0

/* MQTT 5.0 CONNACK / AUTH reason codes */
#define MQTT5_RC_SUCCESS         0x00
#define MQTT5_RC_CONTINUE_AUTH   0x18
#define MQTT5_RC_RE_AUTHENTICATE 0x19
#define MQTT5_RC_BAD_AUTH        0x86
#define MQTT5_RC_NOT_AUTHORIZED  0x87

/* MQTT 5.0 property identifiers */
#define MQTT5_PROP_AUTH_METHOD   0x15   /* UTF-8 string */
#define MQTT5_PROP_AUTH_DATA     0x16   /* binary data */

/* Supported Enhanced Authentication method name */
#define IOTGW_AUTH_METHOD  "IOTGW-HMAC-SHA256"
#define IOTGW_CHALLENGE_LEN 32

/* MQTT 3.1.1 CONNACK return codes */
#define MQTT311_RC_ACCEPTED      0x00
#define MQTT311_RC_BAD_CREDS     0x04
#define MQTT311_RC_NOT_AUTHORIZED 0x05

/* Receive buffer — must fit the largest expected inbound packet */
#define RECV_BUF_SIZE (MSG_PAYLOAD_MAX + 256)

/* ------------------------------------------------------------------ */
/* Context                                                             */
/* ------------------------------------------------------------------ */
typedef struct {
    uint16_t      port;
    ingress_auth_store_t auth_store;
    QueueHandle_t out_queue;
    TaskHandle_t  task;
    int           listen_sock;
    bool          running;
    char          pipeline_id[16];
} mqtt_listen_ctx_t;

/* ------------------------------------------------------------------ */
/* MQTT variable-length integer decoder                                */
/* Returns number of bytes consumed, or -1 on error / need-more-data  */
/* ------------------------------------------------------------------ */
static int mqtt_decode_varlen(const uint8_t *buf, int avail, uint32_t *out)
{
    uint32_t val = 0;
    int shift = 0;
    for (int i = 0; i < 4 && i < avail; i++) {
        uint8_t b = buf[i];
        val |= (uint32_t)(b & 0x7F) << shift;
        shift += 7;
        if (!(b & 0x80)) {
            *out = val;
            return i + 1;
        }
    }
    return -1; /* incomplete */
}

/* ------------------------------------------------------------------ */
/* Read exactly n bytes from socket, blocking                          */
/* Returns 0 on success, -1 on peer close or error                    */
/* ------------------------------------------------------------------ */
static int recv_exact(int sock, uint8_t *buf, int n)
{
    int total = 0;
    while (total < n) {
        int r = recv(sock, buf + total, n - total, 0);
        if (r <= 0) return -1;
        total += r;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Read one MQTT packet from socket into buf                           */
/* Returns packet type byte, fills *rlen with remaining-length value   */
/* and positions *payload at the variable-header start in buf.         */
/* Returns -1 on error / disconnect.                                   */
/* ------------------------------------------------------------------ */
static int mqtt_recv_packet(int sock, uint8_t *buf, int buf_max,
                            uint32_t *rlen, uint8_t **payload)
{
    /* Read fixed header byte */
    if (recv_exact(sock, buf, 1) < 0) return -1;
    uint8_t ptype = buf[0];

    /* Read remaining-length (up to 4 bytes) */
    uint32_t remaining = 0;
    int vlen_bytes = 0;
    for (int i = 0; i < 4; i++) {
        uint8_t b;
        if (recv_exact(sock, &b, 1) < 0) return -1;
        remaining |= (uint32_t)(b & 0x7F) << (7 * i);
        vlen_bytes++;
        if (!(b & 0x80)) break;
    }

    if ((int)remaining > buf_max - 2) {
        /* Packet too large — drain and discard */
        uint8_t discard[64];
        uint32_t left = remaining;
        while (left > 0) {
            int chunk = (left > sizeof(discard)) ? sizeof(discard) : (int)left;
            if (recv_exact(sock, discard, chunk) < 0) return -1;
            left -= chunk;
        }
        *rlen = 0;
        *payload = NULL;
        return (int)ptype;
    }

    if (remaining > 0) {
        if (recv_exact(sock, buf + 1 + vlen_bytes, (int)remaining) < 0) return -1;
    }

    *rlen = remaining;
    *payload = buf + 1 + vlen_bytes;
    return (int)ptype;
}

/* ------------------------------------------------------------------ */
/* Read a 2-byte big-endian length-prefixed UTF-8 string from p       */
/* Copies up to (max-1) bytes into out. Returns bytes consumed or -1  */
/* ------------------------------------------------------------------ */
static int read_mqtt_string(const uint8_t *p, int avail,
                            char *out, int max_out)
{
    if (avail < 2) return -1;
    int slen = ((int)p[0] << 8) | p[1];
    if (avail < 2 + slen) return -1;
    int copy = (slen < max_out - 1) ? slen : max_out - 1;
    memcpy(out, p + 2, copy);
    out[copy] = '\0';
    return 2 + slen;
}

/* ------------------------------------------------------------------ */
/* Read a 2-byte big-endian length-prefixed binary blob               */
/* ------------------------------------------------------------------ */
static int read_mqtt_bytes(const uint8_t *p, int avail,
                           uint8_t *out, int max_out, int *out_len)
{
    if (avail < 2) return -1;
    int blen = ((int)p[0] << 8) | p[1];
    if (avail < 2 + blen) return -1;
    int copy = (blen < max_out) ? blen : max_out;
    memcpy(out, p + 2, copy);
    *out_len = copy;
    return 2 + blen;
}

/* ------------------------------------------------------------------ */
/* Parse CONNECT packet variable header + payload                      */
/* Returns 0 on success, -1 on malformed packet                        */
/* ------------------------------------------------------------------ */
static int mqtt_parse_connect(const uint8_t *p, uint32_t rlen,
                              uint8_t *proto_ver_out,
                              char *client_id, int cid_max,
                              char *username,  int user_max,
                              uint8_t *password, int pass_max, int *pass_len)
{
    if (rlen < 6) return -1;
    int pos = 0;

    /* Protocol name: 2-byte length + "MQTT" */
    int name_len = ((int)p[0] << 8) | p[1];
    pos += 2 + name_len;
    if (pos + 2 > (int)rlen) return -1;

    /* Protocol level */
    uint8_t proto_ver = p[pos++];
    *proto_ver_out = proto_ver;

    /* Connect flags */
    uint8_t flags = p[pos++];
    bool has_username = (flags & 0x80) != 0;
    bool has_password = (flags & 0x40) != 0;
    bool has_will     = (flags & 0x04) != 0;
    uint8_t will_qos  = (flags >> 3) & 0x03;

    /* Keep Alive (2 bytes) */
    pos += 2;

    /* MQTT 5.0: Connect Properties (skip) */
    if (proto_ver == 5) {
        if (pos >= (int)rlen) return -1;
        uint32_t prop_len = 0;
        int vl = mqtt_decode_varlen(p + pos, (int)rlen - pos, &prop_len);
        if (vl < 0) return -1;
        pos += vl + (int)prop_len;
    }

    /* Payload: Client ID */
    int n = read_mqtt_string(p + pos, (int)rlen - pos, client_id, cid_max);
    if (n < 0) return -1;
    pos += n;

    /* Will properties + topic + message (MQTT 5.0 / 3.1.1) */
    if (has_will) {
        if (proto_ver == 5) {
            /* Will Properties */
            uint32_t wp_len = 0;
            int vl = mqtt_decode_varlen(p + pos, (int)rlen - pos, &wp_len);
            if (vl < 0) return -1;
            pos += vl + (int)wp_len;
        }
        /* Will Topic */
        char tmp[64];
        n = read_mqtt_string(p + pos, (int)rlen - pos, tmp, sizeof(tmp));
        if (n < 0) return -1;
        pos += n;
        /* Will Message */
        n = read_mqtt_string(p + pos, (int)rlen - pos, tmp, sizeof(tmp));
        if (n < 0) return -1;
        pos += n;
        (void)will_qos;
    }

    /* Username */
    username[0] = '\0';
    if (has_username) {
        n = read_mqtt_string(p + pos, (int)rlen - pos, username, user_max);
        if (n < 0) return -1;
        pos += n;
    }

    /* Password */
    *pass_len = 0;
    if (has_password) {
        /* MQTT 5.0: password is binary (length-prefixed bytes) */
        /* MQTT 3.1.1: also length-prefixed UTF-8, treat as bytes */
        n = read_mqtt_bytes(p + pos, (int)rlen - pos,
                            password, pass_max, pass_len);
        if (n < 0) return -1;
        pos += n;
    }

    return 0;
}

/* ------------------------------------------------------------------ */
/* Parse PUBLISH variable header, extract topic/payload/QoS/pkt_id    */
/* Returns 0 on success, -1 on malformed packet                        */
/* ------------------------------------------------------------------ */
static int mqtt_parse_publish(const uint8_t *fixed_hdr,
                              const uint8_t *p, uint32_t rlen,
                              uint8_t proto_ver,
                              char *topic, int topic_max,
                              const uint8_t **payload_out, int *payload_len,
                              uint16_t *pkt_id, uint8_t *qos_out)
{
    uint8_t qos = (*fixed_hdr >> 1) & 0x03;
    *qos_out = qos;
    *pkt_id  = 0;

    int pos = 0;

    /* Topic */
    int n = read_mqtt_string(p, (int)rlen, topic, topic_max);
    if (n < 0) return -1;
    pos += n;

    /* Packet identifier (QoS 1 and 2 only) */
    if (qos > 0) {
        if ((int)rlen - pos < 2) return -1;
        *pkt_id = ((uint16_t)p[pos] << 8) | p[pos + 1];
        pos += 2;
    }

    /* MQTT 5.0: Publish Properties (skip) */
    if (proto_ver == 5) {
        uint32_t prop_len = 0;
        int vl = mqtt_decode_varlen(p + pos, (int)rlen - pos, &prop_len);
        if (vl < 0) return -1;
        pos += vl + (int)prop_len;
    }

    /* Remaining bytes are the application payload */
    *payload_out = p + pos;
    *payload_len = (int)rlen - pos;
    if (*payload_len < 0) *payload_len = 0;

    return 0;
}

/* ------------------------------------------------------------------ */
/* Send CONNACK                                                         */
/* ------------------------------------------------------------------ */
static void send_connack(int sock, uint8_t proto_ver, uint8_t reason_code)
{
    uint8_t pkt[5];
    int len;
    if (proto_ver == 5) {
        /* MQTT 5.0: fixed(2) + [session_present, reason_code, prop_len=0] */
        pkt[0] = MQTT_PKT_CONNACK;
        pkt[1] = 3;    /* remaining length */
        pkt[2] = 0x00; /* session present: false */
        pkt[3] = reason_code;
        pkt[4] = 0x00; /* properties length: 0 */
        len = 5;
    } else {
        /* MQTT 3.1.1: fixed(2) + [session_present, return_code] */
        pkt[0] = MQTT_PKT_CONNACK;
        pkt[1] = 2;
        pkt[2] = 0x00;
        pkt[3] = reason_code;
        len = 4;
    }
    send(sock, pkt, len, 0);
}

/* ------------------------------------------------------------------ */
/* Send PUBACK (QoS 1 acknowledgement)                                 */
/* ------------------------------------------------------------------ */
static void send_puback(int sock, uint8_t proto_ver, uint16_t pkt_id)
{
    /*
     * Remaining length = 2 (packet identifier only) is valid for both
     * MQTT 3.1.1 and MQTT 5.0.  The 5.0 spec §3.4.2.1 states that when
     * remaining length == 2 the reason code defaults to 0x00 (Success).
     */
    uint8_t pkt[4] = {
        MQTT_PKT_PUBACK,
        0x02,
        (uint8_t)(pkt_id >> 8),
        (uint8_t)(pkt_id & 0xFF),
    };
    send(sock, pkt, sizeof(pkt), 0);
    (void)proto_ver;
}

/* ------------------------------------------------------------------ */
/* Send PINGRESP                                                        */
/* ------------------------------------------------------------------ */
static void send_pingresp(int sock)
{
    uint8_t pkt[2] = { MQTT_PKT_PINGRESP, 0x00 };
    send(sock, pkt, 2, 0);
}

/* ------------------------------------------------------------------ */
/* MQTT 5.0 Enhanced Authentication (IOTGW-HMAC-SHA256)                */
/*                                                                     */
/* Flow:                                                               */
/*   1. Client CONNECT with auth_method="IOTGW-HMAC-SHA256",          */
/*      auth_data=device_id                                            */
/*   2. Server sends AUTH(Continue) with auth_data=32-byte challenge   */
/*   3. Client sends AUTH(Continue) with auth_data=HMAC(psk, challenge)*/
/*   4. Server verifies HMAC and sends CONNACK(Success) or            */
/*      CONNACK(NotAuthorized)                                         */
/* ------------------------------------------------------------------ */

/*
 * Send an AUTH packet with the specified reason code and auth properties.
 */
static void send_auth_packet(int sock, uint8_t reason_code,
                             const char *auth_method,
                             const uint8_t *auth_data, uint16_t auth_data_len)
{
    uint8_t pkt[256];
    int pos = 0;

    /* Fixed header placeholder */
    pkt[pos++] = MQTT_PKT_AUTH;
    int rlen_pos = pos++;  /* remaining length written later */

    /* Reason code */
    pkt[pos++] = reason_code;

    /* Properties */
    int prop_start = pos;
    int prop_len_pos = pos++; /* properties length placeholder */

    /* Auth Method property */
    if (auth_method) {
        uint16_t mlen = (uint16_t)strlen(auth_method);
        pkt[pos++] = MQTT5_PROP_AUTH_METHOD;
        pkt[pos++] = (uint8_t)(mlen >> 8);
        pkt[pos++] = (uint8_t)(mlen & 0xFF);
        memcpy(pkt + pos, auth_method, mlen);
        pos += mlen;
    }

    /* Auth Data property */
    if (auth_data && auth_data_len > 0) {
        pkt[pos++] = MQTT5_PROP_AUTH_DATA;
        pkt[pos++] = (uint8_t)(auth_data_len >> 8);
        pkt[pos++] = (uint8_t)(auth_data_len & 0xFF);
        memcpy(pkt + pos, auth_data, auth_data_len);
        pos += auth_data_len;
    }

    /* Fill in properties length (single byte, max 127) */
    uint8_t prop_len = (uint8_t)(pos - prop_start - 1);
    pkt[prop_len_pos] = prop_len;

    /* Fill in remaining length */
    uint8_t remaining = (uint8_t)(pos - 2);
    pkt[rlen_pos] = remaining;

    send(sock, pkt, pos, 0);
}

/*
 * Parse the Auth Method and Auth Data properties from an AUTH or CONNECT
 * packet's properties section.
 *
 * Returns 0 on success (at least auth_method found), -1 on parse failure.
 */
static int parse_auth_properties(const uint8_t *props, int props_len,
                                 char *auth_method, int method_max,
                                 uint8_t *auth_data, int data_max,
                                 int *auth_data_len)
{
    auth_method[0] = '\0';
    *auth_data_len = 0;
    int pos = 0;

    while (pos < props_len) {
        uint8_t prop_id = props[pos++];
        if (pos >= props_len) return -1;

        if (prop_id == MQTT5_PROP_AUTH_METHOD) {
            if (pos + 2 > props_len) return -1;
            int slen = ((int)props[pos] << 8) | props[pos + 1];
            pos += 2;
            if (pos + slen > props_len) return -1;
            int copy = (slen < method_max - 1) ? slen : method_max - 1;
            memcpy(auth_method, props + pos, copy);
            auth_method[copy] = '\0';
            pos += slen;
        } else if (prop_id == MQTT5_PROP_AUTH_DATA) {
            if (pos + 2 > props_len) return -1;
            int dlen = ((int)props[pos] << 8) | props[pos + 1];
            pos += 2;
            if (pos + dlen > props_len) return -1;
            int copy = (dlen < data_max) ? dlen : data_max;
            memcpy(auth_data, props + pos, copy);
            *auth_data_len = copy;
            pos += dlen;
        } else {
            /* Skip unknown property — assume length-prefixed (UTF-8 pair or binary).
             * This is a simplification; a full parser would handle all property types. */
            if (pos + 2 > props_len) return -1;
            int skip_len = ((int)props[pos] << 8) | props[pos + 1];
            pos += 2 + skip_len;
        }
    }

    return (auth_method[0] != '\0') ? 0 : -1;
}

/*
 * Perform the MQTT 5.0 Enhanced Authentication challenge-response.
 *
 * Called after CONNECT when the client specifies auth_method in CONNECT
 * properties. The client sends its device_id as auth_data in CONNECT.
 *
 * Returns ESP_OK if the client successfully responds to the challenge.
 * On success, populates device_id_out with the authenticated device.
 */
static esp_err_t enhanced_auth_challenge(int sock,
                                         const ingress_auth_store_t *auth_store,
                                         const char *client_auth_method,
                                         const uint8_t *client_auth_data,
                                         int client_auth_data_len,
                                         char *device_id_out, int device_id_max)
{
    /* Verify we support the requested method */
    if (strcmp(client_auth_method, IOTGW_AUTH_METHOD) != 0) {
        ESP_LOGW(TAG, "Unsupported auth method: '%s'", client_auth_method);
        return ESP_ERR_NOT_SUPPORTED;
    }

    /* Auth data from CONNECT = device ID */
    if (client_auth_data_len <= 0 || client_auth_data_len >= device_id_max) {
        return ESP_ERR_INVALID_ARG;
    }
    memcpy(device_id_out, client_auth_data, client_auth_data_len);
    device_id_out[client_auth_data_len] = '\0';

    /* Verify device exists in ingress auth store */
    const ingress_auth_entry_t *entry = ingress_auth_find(auth_store, device_id_out);
    if (!entry) return ESP_ERR_NOT_FOUND;

    /* Generate a cryptographically random challenge */
    uint8_t challenge[IOTGW_CHALLENGE_LEN];
    esp_fill_random(challenge, sizeof(challenge));

    /* Send AUTH(Continue) with challenge */
    send_auth_packet(sock, MQTT5_RC_CONTINUE_AUTH,
                     IOTGW_AUTH_METHOD, challenge, IOTGW_CHALLENGE_LEN);

    /* Wait for client AUTH(Continue) with HMAC response */
    static uint8_t auth_buf[RECV_BUF_SIZE];
    uint32_t rlen = 0;
    uint8_t *payload = NULL;
    int ptype = mqtt_recv_packet(sock, auth_buf, sizeof(auth_buf), &rlen, &payload);

    if ((ptype & 0xF0) != MQTT_PKT_AUTH || !payload) {
        ESP_LOGW(TAG, "Expected AUTH response, got 0x%02x", ptype);
        return ESP_ERR_INVALID_RESPONSE;
    }

    /* Parse the AUTH packet: reason_code + properties */
    if (rlen < 2) return ESP_ERR_INVALID_RESPONSE;
    uint8_t auth_rc = payload[0];
    if (auth_rc != MQTT5_RC_CONTINUE_AUTH) {
        ESP_LOGW(TAG, "Client AUTH reason code: 0x%02x", auth_rc);
        return ESP_ERR_INVALID_STATE;
    }

    /* Properties start after reason code + properties length varint */
    uint32_t props_len = 0;
    int vl = mqtt_decode_varlen(payload + 1, (int)rlen - 1, &props_len);
    if (vl < 0) return ESP_ERR_INVALID_RESPONSE;

    char resp_method[32] = {0};
    uint8_t resp_data[64] = {0};
    int resp_data_len = 0;
    if (parse_auth_properties(payload + 1 + vl, (int)props_len,
                              resp_method, sizeof(resp_method),
                              resp_data, sizeof(resp_data),
                              &resp_data_len) < 0) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    /* Verify the response: client should have sent HMAC-SHA256(psk, challenge) */
    if (resp_data_len != 32) {
        ESP_LOGW(TAG, "Invalid HMAC response length: %d", resp_data_len);
        return ESP_ERR_INVALID_STATE;
    }

    /* Per-entry routing: ATECC slot or software HMAC */
    if (entry->atecc_slot >= 0) {
        if (!security_mgr_is_available()) {
            ESP_LOGE(TAG, "ATECC slot %d required for '%s' but unavailable",
                     entry->atecc_slot, device_id_out);
            return ESP_ERR_INVALID_STATE;
        }
        esp_err_t err = security_mgr_hmac_verify(
            entry->atecc_slot, challenge, IOTGW_CHALLENGE_LEN,
            resp_data);
        return err;
    }

    /* Software HMAC verification using stored device PSK.
     * Compute HMAC-SHA256(stored_psk, challenge) and compare. */
    {
        /* Simple HMAC using mbedtls: H(key XOR opad || H(key XOR ipad || message)) */
        uint8_t key_padded[64] = {0};
        size_t klen = entry->secret_len;
        if (klen > 64) klen = 64;
        memcpy(key_padded, entry->secret, klen);

        uint8_t ipad[64], opad[64];
        for (int i = 0; i < 64; i++) {
            ipad[i] = key_padded[i] ^ 0x36;
            opad[i] = key_padded[i] ^ 0x5C;
        }

        /* inner hash: SHA256(ipad || challenge) */
        uint8_t inner[32];
        mbedtls_sha256_context ctx;
        mbedtls_sha256_init(&ctx);
        mbedtls_sha256_starts(&ctx, 0);
        mbedtls_sha256_update(&ctx, ipad, 64);
        mbedtls_sha256_update(&ctx, challenge, IOTGW_CHALLENGE_LEN);
        mbedtls_sha256_finish(&ctx, inner);
        mbedtls_sha256_free(&ctx);

        /* outer hash: SHA256(opad || inner) */
        uint8_t expected[32];
        mbedtls_sha256_init(&ctx);
        mbedtls_sha256_starts(&ctx, 0);
        mbedtls_sha256_update(&ctx, opad, 64);
        mbedtls_sha256_update(&ctx, inner, 32);
        mbedtls_sha256_finish(&ctx, expected);
        mbedtls_sha256_free(&ctx);

        /* Constant-time compare */
        int cmp = mbedtls_ct_memcmp(resp_data, expected, 32);
        mbedtls_platform_zeroize(expected, sizeof(expected));
        return (cmp == 0) ? ESP_OK : ESP_ERR_INVALID_STATE;
    }
}

/* ------------------------------------------------------------------ */
/* Handle one connected MQTT client                                    */
/* ------------------------------------------------------------------ */
static void handle_client(mqtt_listen_ctx_t *c, int sock)
{
    static uint8_t buf[RECV_BUF_SIZE];

    /* ----- CONNECT ----- */
    uint32_t rlen = 0;
    uint8_t *payload = NULL;
    int ptype = mqtt_recv_packet(sock, buf, sizeof(buf), &rlen, &payload);

    if (ptype != MQTT_PKT_CONNECT || payload == NULL) {
        ESP_LOGW(TAG, "Expected CONNECT, got 0x%02x — dropping client", ptype);
        return;
    }

    char     client_id[64]  = {0};
    char     username[32]   = {0};
    uint8_t  password[64]   = {0};
    int      pass_len       = 0;
    uint8_t  proto_ver      = 4;

    if (mqtt_parse_connect(payload, rlen, &proto_ver,
                           client_id, sizeof(client_id),
                           username,  sizeof(username),
                           password,  sizeof(password), &pass_len) < 0) {
        ESP_LOGW(TAG, "Malformed CONNECT — dropping client");
        return;
    }

    ESP_LOGI(TAG, "CONNECT from client_id='%s' proto=%u", client_id, proto_ver);

    /* Device authentication */
    char device_id[32]   = {0};
    uint8_t dev_flags    = 0;
    bool    authenticated = !c->auth_store.enabled;

    if (c->auth_store.enabled) {
        /*
         * MQTT 5.0 Enhanced Authentication: if CONNECT properties contain
         * auth_method, use the challenge-response flow instead of
         * username/password.
         */
        bool enhanced_auth_attempted = false;

        if (proto_ver == 5) {
            /* Re-scan CONNECT properties for auth_method/auth_data.
             * Properties start after: protocol_name(var) + level(1) +
             * flags(1) + keepalive(2) */
            int scan_pos = 0;
            int name_len = ((int)payload[0] << 8) | payload[1];
            scan_pos = 2 + name_len + 1 + 1 + 2; /* skip to properties */
            if (scan_pos < (int)rlen) {
                uint32_t prop_len = 0;
                int vl = mqtt_decode_varlen(payload + scan_pos,
                                            (int)rlen - scan_pos, &prop_len);
                if (vl > 0 && prop_len > 0) {
                    char conn_auth_method[32] = {0};
                    uint8_t conn_auth_data[64] = {0};
                    int conn_auth_data_len = 0;

                    if (parse_auth_properties(
                            payload + scan_pos + vl, (int)prop_len,
                            conn_auth_method, sizeof(conn_auth_method),
                            conn_auth_data, sizeof(conn_auth_data),
                            &conn_auth_data_len) == 0) {

                        enhanced_auth_attempted = true;
                        ESP_LOGI(TAG, "Enhanced auth: method='%s'",
                                 conn_auth_method);

                        esp_err_t ea_err = enhanced_auth_challenge(
                            sock, &c->auth_store, conn_auth_method,
                            conn_auth_data, conn_auth_data_len,
                            device_id, sizeof(device_id));
                        if (ea_err == ESP_OK) {
                            dev_flags = DEV_FLAG_AUTHENTICATED | DEV_FLAG_KNOWN_DEVICE;
                            device_registry_update_seen(device_id);
                            authenticated = true;
                            ESP_LOGI(TAG, "Device '%s' authenticated via Enhanced Auth",
                                     device_id);
                        } else {
                            ESP_LOGW(TAG, "Enhanced auth failed for device '%s'",
                                     device_id);
                            send_connack(sock, proto_ver, MQTT5_RC_NOT_AUTHORIZED);
                            return;
                        }
                    }
                }
            }
        }

        /* Fall back to username/password auth if Enhanced Auth was not used */
        if (!enhanced_auth_attempted) {
            if (username[0] == '\0') {
                ESP_LOGW(TAG, "No username in CONNECT — rejecting");
                uint8_t rc = (proto_ver == 5) ? MQTT5_RC_BAD_AUTH : MQTT311_RC_BAD_CREDS;
                send_connack(sock, proto_ver, rc);
                return;
            }

            esp_err_t err = ingress_auth_authenticate(
                &c->auth_store, username, password, (size_t)pass_len);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "Auth failed for device '%s'", username);
                uint8_t rc = (proto_ver == 5) ? MQTT5_RC_NOT_AUTHORIZED
                                              : MQTT311_RC_NOT_AUTHORIZED;
                send_connack(sock, proto_ver, rc);
                return;
            }

            if (!msg_device_id_valid(username)) {
                ESP_LOGW(TAG, "Invalid device_id from username '%s'", username);
                uint8_t rc = (proto_ver == 5) ? MQTT5_RC_NOT_AUTHORIZED
                                              : MQTT311_RC_NOT_AUTHORIZED;
                send_connack(sock, proto_ver, rc);
                return;
            }
            strlcpy(device_id, username, sizeof(device_id));
            dev_flags = DEV_FLAG_AUTHENTICATED | DEV_FLAG_KNOWN_DEVICE;
            device_registry_update_seen(device_id);
            authenticated = true;
            ESP_LOGI(TAG, "Device '%s' authenticated", device_id);
        }
    }

    send_connack(sock, proto_ver, MQTT5_RC_SUCCESS);
    ESP_LOGI(TAG, "Client '%s' connected (MQTT %s)",
             client_id, proto_ver == 5 ? "5.0" : "3.1.1");

    /* ----- Packet loop ----- */
    while (c->running) {
        ptype = mqtt_recv_packet(sock, buf, sizeof(buf), &rlen, &payload);
        if (ptype < 0) {
            ESP_LOGI(TAG, "Client '%s' disconnected", client_id);
            break;
        }

        uint8_t ptype_masked = (uint8_t)ptype & 0xF0;

        if (ptype_masked == MQTT_PKT_PUBLISH) {
            if (payload == NULL) continue; /* oversized — already drained */

            char topic[64] = {0};
            const uint8_t *app_payload = NULL;
            int app_len = 0;
            uint16_t pkt_id = 0;
            uint8_t  qos = 0;
            uint8_t  fixed = (uint8_t)ptype;

            if (mqtt_parse_publish(&fixed, payload, rlen, proto_ver,
                                   topic, sizeof(topic),
                                   &app_payload, &app_len,
                                   &pkt_id, &qos) < 0) {
                ESP_LOGW(TAG, "Malformed PUBLISH — skipping");
                continue;
            }

            message_envelope_t *msg = msg_pool_alloc(qos > 0 ? 1 : 0);
            if (!msg) {
                ESP_LOGW(TAG, "Pool exhausted, dropping PUBLISH");
                /* Still send PUBACK to avoid client stall */
                if (qos == 1) send_puback(sock, proto_ver, pkt_id);
                continue;
            }

            strlcpy(msg->topic, topic, sizeof(msg->topic));

            int copy = (app_len > (int)MSG_PAYLOAD_MAX) ? (int)MSG_PAYLOAD_MAX : app_len;
            if (copy > 0 && app_payload) {
                memcpy(msg->payload, app_payload, copy);
            }
            msg->payload_len = (uint16_t)copy;
            msg->qos         = qos > 1 ? 1 : qos; /* cap at QoS 1 */
            strlcpy(msg->source_id,   "mqtt_listen",   sizeof(msg->source_id));
            strlcpy(msg->pipeline_id, c->pipeline_id,  sizeof(msg->pipeline_id));
            strlcpy(msg->device_id,   device_id,       sizeof(msg->device_id));
            msg->device_flags = dev_flags;

            if (authenticated) {
                if (xQueueSend(c->out_queue, &msg, pdMS_TO_TICKS(100)) != pdTRUE) {
                    ESP_LOGW(TAG, "Pipeline queue full, dropping PUBLISH");
                    msg_pool_free(msg);
                }
            } else {
                dlq_push(msg, DLQ_REASON_AUTH_FAILED, 0);
                msg_pool_free(msg);
            }

            if (qos == 1) send_puback(sock, proto_ver, pkt_id);

        } else if (ptype == MQTT_PKT_PINGREQ) {
            send_pingresp(sock);

        } else if ((ptype & 0xF0) == MQTT_PKT_DISCONNECT) {
            ESP_LOGI(TAG, "Client '%s' sent DISCONNECT", client_id);
            break;

        } else {
            /* SUBSCRIBE, UNSUBSCRIBE, etc. — ignore silently */
            ESP_LOGD(TAG, "Ignoring packet type 0x%02x", ptype);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Accept loop task                                                    */
/* ------------------------------------------------------------------ */
static void mqtt_accept_task(void *arg)
{
    mqtt_listen_ctx_t *c = (mqtt_listen_ctx_t *)arg;

    struct sockaddr_in addr = {
        .sin_family      = AF_INET,
        .sin_port        = htons(c->port),
        .sin_addr.s_addr = INADDR_ANY,
    };

    c->listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (c->listen_sock < 0) {
        ESP_LOGE(TAG, "Failed to create listen socket");
        vTaskDelete(NULL);
        return;
    }

    int opt = 1;
    setsockopt(c->listen_sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    if (bind(c->listen_sock, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        ESP_LOGE(TAG, "Bind failed on port %u", c->port);
        close(c->listen_sock);
        vTaskDelete(NULL);
        return;
    }

    if (listen(c->listen_sock, 1) != 0) {
        ESP_LOGE(TAG, "listen() failed");
        close(c->listen_sock);
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "MQTT broker listening on port %u", c->port);

    while (c->running) {
        struct sockaddr_in client_addr;
        socklen_t addr_len = sizeof(client_addr);
        int client_sock = accept(c->listen_sock,
                                 (struct sockaddr *)&client_addr, &addr_len);
        if (client_sock < 0) continue;

        ESP_LOGI(TAG, "Incoming MQTT connection from %s",
                 inet_ntoa(client_addr.sin_addr));

        /* Set a receive timeout so that port-probe connections (nc -z) or
         * stale clients that connect but never send data don't block the
         * sequential accept loop indefinitely. */
        struct timeval tv = { .tv_sec = 30, .tv_usec = 0 };
        setsockopt(client_sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

        handle_client(c, client_sock);
        close(client_sock);
    }

    close(c->listen_sock);
    c->listen_sock = -1;
    vTaskDelete(NULL);
}

/* ------------------------------------------------------------------ */
/* Module callbacks                                                    */
/* ------------------------------------------------------------------ */
static esp_err_t mqtt_listen_init(const cJSON *config, void **ctx)
{
    mqtt_listen_ctx_t *c = calloc(1, sizeof(mqtt_listen_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    c->listen_sock = -1;

    const cJSON *j;
    j = cJSON_GetObjectItem(config, "port");
    c->port = cJSON_IsNumber(j) ? (uint16_t)j->valueint : 1883;

    ingress_auth_load(&c->auth_store, cJSON_GetObjectItem(config, "auth"));

    ESP_LOGI(TAG, "mqtt_listen: port=%u auth=%d", c->port, c->auth_store.enabled);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t mqtt_listen_start(void *ctx, QueueHandle_t out_queue)
{
    mqtt_listen_ctx_t *c = (mqtt_listen_ctx_t *)ctx;
    c->out_queue = out_queue;
    c->running   = true;

    BaseType_t ret = xTaskCreate(mqtt_accept_task, "mqtt_listen",
                                  4096, c, 3, &c->task);
    return (ret == pdPASS) ? ESP_OK : ESP_FAIL;
}

static void mqtt_listen_stop(void *ctx)
{
    mqtt_listen_ctx_t *c = (mqtt_listen_ctx_t *)ctx;
    if (c) {
        c->running = false;
        if (c->listen_sock >= 0) close(c->listen_sock);
        vTaskDelay(pdMS_TO_TICKS(200));
        free(c);
    }
}

/* ------------------------------------------------------------------ */
/* Module descriptor                                                   */
/* ------------------------------------------------------------------ */
const module_descriptor_t mqtt_listen_descriptor = {
    .name  = "mqtt_listen",
    .type  = MODULE_INGRESS,
    .init  = mqtt_listen_init,
    .start = mqtt_listen_start,
    .stop  = mqtt_listen_stop,
};
