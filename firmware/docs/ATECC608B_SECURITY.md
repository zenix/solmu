# SOLMU — ATECC608B Security Features

This document describes all security features provided by the **ATECC608B** hardware
security module integrated into the SOLMU gateway firmware running on the
ESP32-C6-DevKitC-1.

---

## Table of Contents

1. [Overview](#1-overview)
2. [Hardware Setup](#2-hardware-setup)
3. [Slot Allocation](#3-slot-allocation)
4. [Provisioning Workflow](#4-provisioning-workflow)
5. [Device Authentication (Ingress)](#5-device-authentication-ingress)
6. [Payload Signing (Transform)](#6-payload-signing-transform)
7. [Cloud Egress Authentication](#7-cloud-egress-authentication)
8. [TLS & Certificate Management](#8-tls--certificate-management)
9. [Configuration OTA Verification](#9-configuration-ota-verification)
10. [WiFi Credential Protection](#10-wifi-credential-protection)
11. [Software Fallback Strategy](#11-software-fallback-strategy)
12. [Security Hardening Details](#12-security-hardening-details)
13. [System Test Coverage](#13-system-test-coverage)

---

## 1. Overview

The ATECC608B is a Microchip secure element that provides hardware-backed
cryptographic operations. The gateway uses it for:

- **Device authentication** — HMAC-SHA256 challenge-response and signed requests
  for HTTP, TCP, and MQTT ingress (slot 4)
- **Payload signing** — ECDSA P-256 signatures on outbound data (slot 0)
- **Cloud credentials** — Azure IoT Hub SAS token generation (slot 1)
- **TLS certificates** — Device certificate storage for mTLS with AWS IoT and
  GCP Workload Identity Federation (slot 8)
- **Config verification** — HMAC integrity check on over-the-air configuration
  updates (slot 1)
- **Credential encryption** — Hardware AES-128-GCM for encrypting stored
  credentials at rest (slot 6, with rotation key in slot 7)
- **Key derivation** — HMAC-based KDF master key for deriving per-purpose
  keys (slot 13)
- **WiFi credential protection** — HMAC-SHA256 challenge-response for WiFi
  provisioning changes, and boot-time HMAC verification of NVS-stored WiFi
  credentials (slot 15)

All cryptographic keys are generated inside the chip and never leave it. The
firmware accesses the chip through Microchip's **CryptoAuthLib** (`esp-cryptoauthlib`)
via the `security_mgr` wrapper component.

---

## 2. Hardware Setup

| Parameter | Value |
|-----------|-------|
| Chip | ATECC608B (or ATECC608C) |
| Interface | I2C |
| SDA | GPIO 6 (`CONFIG_ATECC608C_I2C_SDA`) |
| SCL | GPIO 7 (`CONFIG_ATECC608C_I2C_SCL`) |
| Address | 0x60 (7-bit) |
| Baud rate | 100 kHz |
| Wake delay | 1500 us |

The firmware initializes the chip early in the boot sequence via
`security_mgr_init()` in `main.c`. If the chip is not detected, the system
continues with software-only fallbacks — no hard dependency.

### Wake Recovery

The ATECC608B enters a low-power sleep state after inactivity. CryptoAuthLib
may return `ATCA_WAKE_SUCCESS` (not a real error) when the chip needs to be
woken. The firmware handles this transparently with the `ATECC_RETRY_ON_WAKE`
macro, which performs an `atcab_release()` + `atcab_init()` cycle and retries
the operation.

---

## 3. Slot Allocation

| Slot | Name | Key Type | Purpose | After Lock |
|------|------|----------|---------|------------|
| 0 | Identity Key | ECC P-256 (private) | ECDSA payload signing, device identity | Secret, sign-only |
| 1 | Config HMAC | SHA/HMAC (32 bytes) | Azure SAS tokens, OTA config verification | Secret, HMAC-only |
| 2 | FW Sign Pubkey | ECC P-256 (public) | Firmware signature verification | Writable |
| 3 | Ephemeral TLS | ECC P-256 (private) | TLS handshake / ECDH | Secret, sign-only |
| 4 | PSK HMAC Primary | SHA/HMAC (32 bytes) | Device auth for HTTP, TCP, MQTT ingress | Secret, HMAC-only |
| 5 | PSK HMAC Backup | SHA/HMAC (32 bytes) | Device auth fallback / key rotation | Secret, HMAC-only |
| 6 | Credential AES | AES-128 | Credential encryption (hardware AES-GCM) | Secret, AES-only |
| 7 | Credential AES Rotate | AES-128 | AES key rotation / second domain | Secret, AES-only |
| 8 | Device Certificate | Data blob (416 B) | X.509 cert for mTLS (AWS, GCP, TCP) | **Always writable** |
| 9 | Signer CA Cert | Data blob | Signer CA certificate | Writable |
| 10 | OTA Verify Key | ECC P-256 (public) | OTA firmware signature verification | Writable |
| 11 | Root CA Cert | Data blob | Root CA certificate / general | Writable |
| 12 | General Data | Data blob | General purpose storage | Writable |
| 13 | KDF Master | SHA/HMAC (32 bytes) | HMAC-based key derivation master key | Secret, HMAC-only |
| 14 | General Data | Data blob | General purpose storage | Writable |
| 15 | WiFi Prov Auth | SHA/HMAC (32 bytes) | WiFi credential protection (CLI challenge + boot HMAC) | Secret, HMAC-only |

Slot defines are in `components/gateway_security/include/security_mgr.h`.

Slots 0 and 3 hold ECC private keys (generated on-chip, never exportable).
Slots 1, 4, 5, 13, and 15 hold symmetric HMAC keys (written during provisioning,
then locked). Slots 6 and 7 hold AES-128 keys for hardware-accelerated
encryption (keys never leave the chip). Slots 8–12 and 14 are data/public-key
slots that remain writable after data zone lock.

---

## 4. Provisioning Workflow

Provisioning is an eight-step process executed via dedicated ESP-IDF apps in
`scripts/provision_atecc608b/`. Steps 3 and 5 are **irreversible** — they lock
the config and data zones permanently.

```
Step 1          Step 2            Step 3              Step 4
Read Info  -->  Write Config  --> Lock Config Zone --> Generate Keys
(read-only)     (slot perms)      (IRREVERSIBLE)      (ECC + HMAC + AES)
                                                          |
                                                          v
                Step 7 & 8        Step 6              Step 5
                Write Cert/Key<-- Verify         <--  Lock Data Zone
                (slots 8/10)      (14 tests)          (IRREVERSIBLE)
```

> For detailed step-by-step instructions, see
> [ATECC608B_PROVISIONING.md](ATECC608B_PROVISIONING.md).

### Step 1 — Read Information
Read chip revision, serial number, and config zone lock status.

### Step 2 — Write Config Zone
Write per-slot access permissions (SlotConfig bytes 20–51) and key types
(KeyConfig bytes 96–127). Also sets AES_Enable (byte 13), WDG_LONG watchdog
(byte 19), and KDF_AES_EN (byte 90).

### Step 3 — Lock Config Zone
Permanently locks the slot configuration. Required before key generation.

### Step 4 — Generate Keys & Write HMAC/AES Keys
- **Slot 0**: Generate ECC P-256 identity key pair (outputs public key)
- **Slot 3**: Generate ECC P-256 ephemeral key pair (outputs public key)
- **Slot 1**: Write random 32-byte HMAC key (outputs key hex)
- **Slot 4**: Write random 32-byte HMAC key (outputs key hex)
- **Slot 5**: Write random 32-byte HMAC key (outputs key hex)
- **Slot 6**: Write random AES-128 key (credential encryption, NOT printed)
- **Slot 7**: Write random AES-128 key (rotation, NOT printed)
- **Slot 13**: Write random 32-byte HMAC key (KDF master, outputs key hex)
- **Slot 15**: Write random 32-byte HMAC key (future auth, outputs key hex)

> **Save the output from this step.** After data zone lock (step 5), HMAC keys
> in slots 1, 4, 5, 13, 15 can never be read back. AES keys in slots 6 and 7
> never leave the chip at all.

### Step 5 — Lock Data Zone
Permanently locks the data zone. Secret keys in slots 0, 1, 3, 4, 5, 6, 7, 13,
15 are now protected from external reads. Writable slots (2, 8–12, 14) remain
accessible.

### Step 6 — Verify Provisioning
Runs 14 automated tests covering every provisioned slot: ECDSA sign/verify
(slots 0, 3), HMAC (slots 1, 4, 5, 13, 15), AES-GCM roundtrip (slots 6, 7),
counter increment, and RNG quality.

### Step 7 — Write Device Certificate
Writes a DER-encoded X.509 certificate to slot 8 (up to 416 bytes). This step
can be repeated even after data zone lock, allowing certificate renewal.

### Step 8 — Write OTA Verification Key
Writes an ECC P-256 public key to slot 10 (64 bytes). This key is used for firmware OTA signature verification. This step can be repeated at any time, allowing OTA key rotation.

---

## 5. Device Authentication (Ingress)

The gateway authenticates connecting devices using the ATECC608B slot 4 HMAC
key. Three ingress protocols are supported, each with a production-grade auth
mechanism where the PSK never travels on the wire.

### 5.1. HTTP — HMAC-Signed Requests

**Component:** `http_auth_helper.c`

The client signs each request using its copy of the slot 4 key:

```
Signature = hex(HMAC-SHA256(psk, timestamp + request_uri))
```

**Request headers:**
```
X-Device-Id: sensor_01
X-Device-Timestamp: 1709000000
X-Device-Signature: a3b2f1c4...
```

**Verification flow:**
1. Extract device ID, timestamp, and signature from headers
2. Look up device in registry → get stored PSK
3. Build signing input: `timestamp + request_uri` (e.g., `"1709000000/data"`)
4. Compute HMAC-SHA256 using ATECC slot 4 (or software fallback)
5. Constant-time compare with provided signature
6. Accept or reject the request

Also supports legacy Basic Auth (`Authorization: Basic base64(id:psk)`) and
Bearer Token for backward compatibility.

### 5.2. TCP — HMAC-Signed Auth Frame

**Component:** `tcp_listen.c`

The first frame on a TCP connection must be a JSON auth frame:

```json
{"id": "sensor_01", "ts": "1709000000", "sig": "a3b2f1c4..."}
```

Where `sig = hex(HMAC-SHA256(psk, timestamp))`.

**Verification flow:**
1. Parse JSON auth frame from first TCP receive
2. Look up device by `id` in registry
3. Compute HMAC-SHA256 of timestamp using ATECC slot 4 (or software fallback)
4. Constant-time compare with `sig`
5. Accept or reject; subsequent frames are data

Also supports legacy cleartext token auth (`{"id": "...", "token": "..."}`)
for backward compatibility.

### 5.3. MQTT — Enhanced Authentication (IOTGW-HMAC-SHA256)

**Component:** `mqtt_listen.c`

Uses the **MQTT 5.0 Enhanced Authentication** mechanism for a zero-knowledge
challenge-response protocol:

```
Client                              Server (Gateway)
  |                                    |
  |--- CONNECT ---------------------->|  auth_method = "IOTGW-HMAC-SHA256"
  |    auth_data = device_id           |  auth_data   = device_id
  |                                    |
  |<-- AUTH (Continue) ----------------|  auth_data = 32-byte random challenge
  |                                    |
  |--- AUTH (Continue) -------------->|  auth_data = HMAC-SHA256(psk, challenge)
  |                                    |
  |<-- CONNACK (Success) -------------|  Authenticated
  |                                    |
  |--- PUBLISH ---------------------->|  Data flows
```

The PSK never leaves either side. The server generates a fresh 32-byte random
challenge for each connection attempt.

**Verification flow:**
1. Receive CONNECT with `auth_method="IOTGW-HMAC-SHA256"` and device ID
2. Look up device in registry
3. Generate 32-byte challenge via `esp_fill_random()`
4. Send AUTH(Continue) with challenge
5. Receive client's HMAC response
6. Compute expected HMAC using ATECC slot 4 (or software fallback)
7. Constant-time compare
8. Send CONNACK(Success) or disconnect

Also supports MQTT 3.1.1 username/password fallback.

### 5.4. PSK Key Configuration

Device configs use `psk_hex` to store the raw ATECC slot 4 key as hex:

```json
{
  "id": "sensor_01",
  "auth": {
    "method": "psk",
    "psk_hex": "a3b2f1c4d5e6f7...64 hex chars..."
  }
}
```

The firmware hex-decodes this to raw bytes in `device_registry.c`, ensuring
that the software HMAC path produces identical results to the ATECC hardware
HMAC path (both operate on the same 32-byte key).

---

## 6. Payload Signing (Transform)

**Component:** `sign_payload.c` | **Slot:** 0 (Identity Key)

The `sign_payload` pipeline transform appends an ECDSA P-256 signature to
outbound messages:

1. Compute SHA-256 hash of the message payload → 32-byte digest
2. Sign the digest using ATECC slot 0: `security_mgr_ecdsa_sign(digest, sig)`
3. Append the 64-byte raw signature (R || S, big-endian) to the payload
4. Set the `MSG_FLAG_SIGNED` flag on the message

### Wire Format

The signed output is a single contiguous byte buffer:

```
Offset:  0                          N    N+32              N+64
         ├──── original payload ────┤├──── R (32B) ────┤├──── S (32B) ────┤
         │   e.g. {"value":38}      │  ECDSA R component  ECDSA S component
         └──────────────────────────┴─────────────────────────────────────┘
         Total length = payload_len + 64 bytes
```

R and S are the two integer components of the ECDSA P-256 signature, each
zero-padded to 32 bytes in big-endian byte order. The ATECC608B uses a random
per-signature nonce internally, so each signature is unique even for identical
payloads.

### Verification

A downstream consumer verifies the signature using the slot 0 public key
(64-byte uncompressed point X || Y, output from provisioning step 4):

1. Split: last 64 bytes = signature, remaining bytes = original payload
2. SHA-256 hash the payload → 32-byte digest
3. Decode R (first 32 bytes) and S (last 32 bytes) of the signature
4. Verify the ECDSA signature against the digest using the public key

The test suite includes `tests/system/ecdsa_verify.py` which implements this
verification using the Python `cryptography` library.

If the ATECC is unavailable, the transform is skipped and the message passes
through unsigned.

---

## 7. Cloud Egress Authentication

### 7.1. Azure IoT Hub — SAS Tokens

**Component:** `azure_iot.c` | **Slot:** 1 (Config HMAC)

Azure IoT Hub uses Shared Access Signature (SAS) tokens for device
authentication. The gateway generates these using the ATECC:

```
to_sign   = resource_uri + "\n" + expiry_timestamp
signature = Base64(HMAC-SHA256(slot1_key, to_sign))
token     = "SharedAccessSignature sr={uri}&sig={signature}&se={expiry}"
```

The HMAC is computed entirely inside the ATECC using slot 1. The token is
refreshed periodically (default TTL: 3600 seconds).

### 7.2. AWS IoT — mTLS

**Component:** `aws_iot.c` | **Slot:** 8 (Device Certificate)

AWS IoT uses mutual TLS (mTLS) for device authentication. The gateway loads
its device certificate from ATECC slot 8 and presents it during the TLS
handshake when connecting to the AWS IoT endpoint via HTTPS.

### 7.3. GCP Workload Identity Federation — X.509

**Component:** `gcp_wif.c` | **Slot:** 8 (Device Certificate)

GCP uses X.509 certificate-based authentication through Workload Identity
Federation:

1. Load device certificate from ATECC slot 8
2. mTLS connection to GCP Security Token Service (`/v1/token`)
3. Exchange certificate for an access token
4. Use access token for IAM `generateIdToken` API
5. POST data to Cloud Run with Bearer token

---

## 8. TLS & Certificate Management

**Component:** `tls_helper.c` | **Slot:** 8

### Certificate Storage

- Device certificates are stored in DER format in ATECC slot 8
- Maximum size: 416 bytes (13 blocks of 32 bytes)
- Readable via `security_mgr_get_device_cert()`
- Converted to PEM on-the-fly via `tls_helper_get_device_cert_pem()` when
  needed by TLS libraries

### TCP TLS Server Mode

When `use_tls=true` is set on a `tcp_listen` pipeline, the gateway acts as a
TLS server:

1. Load server certificate from ATECC slot 8
2. Accept TCP connection
3. Wrap socket with `esp_tls_server_session_create()`
4. All subsequent data is encrypted

---

## 9. OTA Verification

### 9.1. Configuration OTA

**Component:** `ota_config.c` | **Slot:** 1 (Config HMAC)

Configuration updates delivered via MQTT are verified using HMAC-SHA256. A version
counter is also checked, but it is not signed:

```json
{
  "json": { "pipelines": [...], "devices": [...] },
  "version": 2,
  "hmac": "a3b2f1c4..."
}
```

**Verification flow:**
1. Receive config update message via MQTT
2. Extract the `json` object and `hmac` field
3. Verify: `HMAC-SHA256(slot1_key, json_string) == hmac`
4. Check `version > stored_version` (NVS `ota_ver`/`cfg`)
5. Persist new version counter to NVS
6. Apply the new configuration
7. Publish ACK with status to MQTT

This prevents unauthorized or tampered configurations from being applied, even
if the MQTT broker is compromised. It does **not** prevent replay: the HMAC does
not cover `version`, so an old signed config can be resent with a higher one.

### 9.2. Model OTA

**Component:** `ota_model.c` | **Slot:** 1 (Config HMAC)

TFLite model updates are delivered via MQTT as chunked transfers and verified
using SHA-256 integrity checks and HMAC-SHA256 authentication. The version
counter is not signed, so replay is possible as in 9.1:

**Verification flow:**
1. On chunk 0: verify security HW available
2. Check `version > stored_version` (NVS `ota_ver`/`model`)
3. Collect the chunks in RAM
4. On last chunk: verify `SHA-256(all_chunks) == sha256` field
5. Verify `HMAC-SHA256(slot1_key, sha256_digest) == hmac` field
6. Erase the model partition and write the verified model
7. Persist new version counter to NVS
8. Reload inference pipeline

---

## 10. WiFi Credential Protection

**Component:** `wifi_prov.c`, `serial_cli.c` | **Slot:** 15 (WiFi Prov Auth)

The gateway protects WiFi credentials stored in NVS against two threats:

1. **Unauthorized CLI changes** — A locked device requires HMAC challenge-response
   to modify WiFi credentials via `wifi set` or `wifi clear`
2. **NVS tampering** — Boot-time HMAC verification detects if an attacker
   overwrote NVS with rogue WiFi credentials (pointing to a rogue AP)

### 10.1. CLI Challenge-Response (serial_cli.c)

When the device is **locked** (credentials have been set), `wifi set` and
`wifi clear` require HMAC authentication:

```
Serial CLI                          Device (ATECC)
  |                                    |
  |--- wifi set ---------------------->|
  |                                    |
  |<-- Challenge: <64-hex nonce> ------|  esp_fill_random(32 bytes)
  |                                    |
  |--- HMAC: <64-hex response> ------>|
  |                                    |  HMAC-SHA256(slot15, nonce || ssid || password)
  |                                    |  constant-time compare
  |<-- OK / Error --------------------|
```

### 10.2. Boot-Time NVS Verification (wifi_prov.c)

When WiFi credentials are injected into NVS (by test scripts or provisioning
tools), an HMAC and nonce can be stored alongside them:

**NVS namespace `wifi` keys:**

| Key | Type | Description |
|-----|------|-------------|
| `ssid` | string | WiFi SSID |
| `password` | string | WiFi password (may be encrypted via crypto_store) |
| `locked` | u8 | 0 = unlocked, 1 = locked |
| `nonce` | blob (32 bytes) | Random nonce used for HMAC computation |
| `hmac` | blob (32 bytes) | `HMAC-SHA256(slot15, nonce \|\| ssid \|\| password)` |

**Boot flow in `wifi_prov_init()`:**

1. Load `ssid` and `password` from NVS
2. Load `nonce` and `hmac` from NVS
3. If both exist AND ATECC is available:
   - Compute `HMAC-SHA256(slot15, nonce || ssid || password)`
   - Constant-time compare against stored `hmac`
   - **Mismatch** → log error, clear credentials, refuse to connect
   - **Match** → proceed with WiFi connection
4. If `hmac`/`nonce` missing → skip verification (backwards compat)
5. If ATECC unavailable → skip verification (graceful degradation)

### 10.3. Automatic WiFi Injection in Tests

Test scripts automatically inject WiFi credentials (with HMAC if
`.wifi_prov_key` exists) into NVS images:

| Test environment | Mechanism |
|------------------|-----------|
| System tests (`run_system_tests.sh`) | `append_wifi_to_csv()` in `gen_nvs_image()` |
| Load tests (`run_load_tests.sh`) | Same (via `common.sh`) |
| E2E tests (`run-e2e.sh provision`) | Inline injection in `provision_device()` |
| Firmware flash (`fw.sh`) | `flash_wifi_nvs()` after firmware flash |
| Unit tests (`run_unit_tests.sh`) | `flash_wifi_nvs()` after firmware flash |

**Setup:**

1. Create `tests/system/.wifi_credentials`:
   ```
   WIFI_SSID=YourNetwork
   WIFI_PASS=YourPassword
   ```
2. Ensure `tests/system/.wifi_prov_key` exists (hex ATECC slot 15 key from
   provisioning step 4)
3. Both files are gitignored

---

## 11. Software Fallback Strategy

The firmware is designed to operate with or without the ATECC present. Every
security operation checks `security_mgr_is_available()` first:

| Feature | With ATECC | Without ATECC |
|---------|-----------|---------------|
| Device HMAC auth | Hardware HMAC (slot 4) | mbedtls HMAC with stored key |
| Payload signing | ECDSA via slot 0 | Skipped (unsigned) |
| Azure SAS tokens | Hardware HMAC (slot 1) | Software HMAC |
| Config / model OTA verify | Hardware HMAC (slot 1) | Disabled: config and model OTA refuse to start |
| Firmware OTA verify | ECDSA, public key in slot 10 | **Not verified**: unsigned images are accepted over MQTT; the HTTP push server refuses |
| WiFi HMAC verify | Hardware HMAC (slot 15) | Skipped (log warning) |
| TLS certificates | Read from slot 8 | Use config-supplied PEM |
| Credential encryption | Hardware AES-GCM (slot 6) | Software AES-256-GCM (dev mode) |

This enables development and testing on boards without the security chip while
maintaining full hardware security in production.

---

## 12. Security Hardening Details

### Constant-Time Comparisons

All authentication paths use constant-time comparison to prevent timing side-channel
attacks:

```c
volatile uint8_t diff = 0;
for (int i = 0; i < len; i++)
    diff |= a[i] ^ b[i];
return (diff == 0);
```

This is implemented in:
- `device_registry.c` — PSK authentication
- `http_auth_helper.c` — HMAC signature verification
- `tcp_listen.c` — HMAC auth frame verification
- `mqtt_listen.c` — Enhanced Auth HMAC verification
- `security_mgr.c` — Generic HMAC verify

### Key Protection

- ECC private keys (slots 0, 3) are generated on-chip and never exportable
- HMAC keys (slots 1, 4, 5, 13, 15) are write-once: written during provisioning,
  then the data zone is locked permanently
- AES keys (slots 6, 7) are written during provisioning and never leave the
  chip — all encryption/decryption happens on-chip via AES-GCM commands
- The firmware never logs or transmits key material
- PSK values in device configs use `psk_hex` (hex-encoded raw bytes) rather
  than human-readable strings, discouraging accidental exposure

### Authentication Protocol Design

- **No cleartext secrets on the wire**: All production auth mechanisms use
  HMAC-signed or challenge-response protocols
- **Fresh challenges**: MQTT Enhanced Auth generates a new random 32-byte
  challenge per connection attempt
- **Replay resistance**: HTTP and TCP auth include timestamps in the signed
  message; the server can enforce a time window (not currently implemented but
  the timestamp is available). OTA channels (config and model) reject
  `version <= stored`, but the version is **not signed**, so an old signed
  payload can be replayed with a higher version

---

## 13. System Test Coverage

The following system tests exercise ATECC608B security features on real
hardware (`--flash` mode only).

### Ingress Authentication (Slot 4 — HMAC)

| Test | Protocol | What It Verifies |
|------|----------|-----------------|
| ST032 | HTTP | HMAC-signed request headers (X-Device-Signature) |
| ST033 | TCP | HMAC-signed JSON auth frame |
| ST034 | MQTT | Enhanced Auth challenge-response (IOTGW-HMAC-SHA256) |

### Egress Payload Signing (Slot 0 — ECDSA)

| Test | Egress Module | What It Verifies |
|------|---------------|-----------------|
| ST038 | mqtt_pub | sign_payload → MQTT publish, ECDSA verified on host |
| ST039 | http_send | sign_payload → HTTP POST, ECDSA verified on host |
| ST040 | https_post | sign_payload → HTTPS POST + auth header, ECDSA verified |
| ST041 | tcp_send | sign_payload → TCP socket, ECDSA verified on host |

The signed egress tests (ST038–ST041) require a `.ecdsa_pubkey` file containing
the slot 0 public key (128 hex chars = 64 bytes X || Y) from provisioning
step 4. Verification is performed by `tests/system/ecdsa_verify.py`.

### WiFi Credential Protection (Slot 15)

| Test | Description |
|------|-------------|
| ST065 | WiFi CLI basic: `wifi scan`, `wifi get` commands |
| ST066 | WiFi set with UNLOCKED credentials (no HMAC needed) |
| ST067 | WiFi set with LOCKED credentials — invalid HMAC rejected |
| ST068 | WiFi set with LOCKED credentials — valid HMAC accepted |

---

## Files Reference

| File | Role |
|------|------|
| `components/gateway_security/security_mgr.c` | ATECC wrapper (init, HMAC, ECDSA, cert) |
| `components/gateway_security/tls_helper.c` | Certificate DER→PEM, mTLS config |
| `components/gateway_core/device_registry.c` | Device auth with ATECC HMAC |
| `components/gateway_ingress/http_auth_helper.c` | HTTP HMAC-signed request auth |
| `components/gateway_ingress/tcp_listen.c` | TCP HMAC-signed auth frame |
| `components/gateway_ingress/mqtt_listen.c` | MQTT 5.0 Enhanced Auth |
| `components/gateway_transforms/sign_payload.c` | ECDSA payload signing |
| `components/gateway_egress/azure_iot.c` | Azure SAS token generation |
| `components/gateway_egress/aws_iot.c` | AWS mTLS with ATECC cert |
| `components/gateway_egress/gcp_wif.c` | GCP WIF with ATECC cert |
| `components/gateway_egress/http_send.c` | Plain HTTP egress (used in ST036/ST039) |
| `components/gateway_provisioning/wifi_prov.c` | WiFi credential storage + boot HMAC verify |
| `components/gateway_ota/ota_config.c` | Config update HMAC verification |
| `scripts/provision_atecc608b/` | Eight-step provisioning tools |
| `docs/ATECC608B_PROVISIONING.md` | Detailed provisioning instructions |
| `tests/system/ecdsa_verify.py` | ECDSA P-256 signature verification (test helper) |
| `tests/system/.ecdsa_pubkey` | Slot 0 public key hex (user-created, gitignored) |
