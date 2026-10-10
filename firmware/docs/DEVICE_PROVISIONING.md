# Device Provisioning Guide

How to add a new sensor (Shelly plug, temperature probe, etc.) to the IoT Edge
Gateway so it can send authenticated data through a pipeline.

Provisioning a device means three things:

1. **Identity** — register the device ID and metadata in the config
2. **Credentials** — generate a PSK, token, or certificate for the device
3. **Configuration** — bind the credentials to an ingress pipeline and push the
   config to the gateway

---

## Table of Contents

1. [Prerequisites](#1-prerequisites)
2. [Quick Start (Development)](#2-quick-start-development)
3. [Production (ATECC608B)](#3-production-atecc608b)
4. [Auth Method Reference](#4-auth-method-reference)
5. [Protocol Examples](#5-protocol-examples)
6. [Certificate Auth (mTLS)](#6-certificate-auth-mtls)
7. [Credential Rotation](#7-credential-rotation)
8. [Troubleshooting](#8-troubleshooting)

---

## 1. Prerequisites

| Requirement | Notes |
|-------------|-------|
| ESP32-C6-DevKitC-1 | Running the gateway firmware |
| Config-UI | `docker compose up` in `config-ui/` |
| ESP-IDF v5.5+ | Only needed for ATECC provisioning |
| openssl | For credential generation (`apt install openssl`) |
| mosquitto-clients | For MQTT testing (`apt install mosquitto-clients`) |
| curl | For HTTP testing |

---

## 2. Quick Start (Development)

This path works **without** an ATECC608B chip.  Credentials are software-only.

### Step 1 — Create the device

**Option A: Config-UI web interface**

1. Open `http://localhost:3000/devices`
2. Click **New Device**
3. Fill in:
   - **ID**: `shelly_kitchen` (max 31 chars, `[A-Za-z0-9_-]`)
   - **Label**: `Kitchen Shelly Plug`
   - **Tags**: `zone=kitchen`, `type=power_meter` (optional)
4. Click **Save**

**Option B: Direct JSON config**

```json
{
  "devices": [
    {
      "id": "shelly_kitchen",
      "label": "Kitchen Shelly Plug",
      "tags": { "zone": "kitchen", "type": "power_meter" }
    }
  ]
}
```

### Step 2 — Generate credentials

Use the included helper script:

```bash
./scripts/gen_credentials.sh
```

Output:

```
PSK (hex, 32 bytes):  a1b2c3d4e5f6...  (64 hex chars)
Token (random):       Gk8xP2mNvQ...    (24 chars)
```

Or generate manually:

```bash
# PSK — 32 random bytes as hex (use with method: psk, field: psk_hex)
openssl rand -hex 32

# Token — random alphanumeric string (use with method: token)
openssl rand -base64 18
```

Save the output.  You will need it in the next step and on the device/client side.

### Step 3 — Add ingress auth to the pipeline

In the Config-UI pipeline editor, select your ingress module (e.g., HTTP Listen)
and open the **Device Authentication** section.  Click **Add device**, select
`shelly_kitchen`, choose the auth method, and paste the credential.

The resulting config JSON looks like:

```json
{
  "pipelines": [{
    "id": "ingest",
    "ingress": {
      "type": "http_listen",
      "config": {
        "port": 8080,
        "auth": {
          "shelly_kitchen": {
            "method": "psk",
            "psk_hex": "a1b2c3d4e5f6..."
          }
        }
      }
    },
    "stages": [],
    "egress": [{ "type": "mqtt_pub", "config": { "broker": "mqtt://localhost:1883", "topic": "gw/out" } }]
  }]
}
```

For **token** auth instead:

```json
"shelly_kitchen": { "method": "token", "token": "Gk8xP2mNvQ..." }
```

For **no auth** (development only):

```json
"shelly_kitchen": { "method": "none" }
```

Or omit the `auth` block entirely to disable authentication on the ingress.

### Step 4 — Push config to the gateway

**Serial (direct USB):**

In Config-UI, go to the configuration page and click **Push > Serial**.

Or via the serial CLI:

```bash
# Paste the full config JSON on one line
echo 'config set {"devices":[...],"pipelines":[...]}' > /dev/ttyACM0
```

**MQTT (over the air):**

In Config-UI, go to the configuration page and click **Push > MQTT**.

The gateway will reload pipelines automatically and publish an ACK.

### Step 5 — Test the connection

**HTTP with PSK (HMAC-signed):**

```bash
DEVICE_ID="shelly_kitchen"
PSK_HEX="a1b2c3d4e5f6..."   # from step 2
TIMESTAMP=$(date +%s)
URI="/ingest"

# Compute HMAC-SHA256(psk, timestamp + uri)
SIGN_INPUT="${TIMESTAMP}${URI}"
SIGNATURE=$(echo -n "$SIGN_INPUT" | openssl dgst -sha256 -mac HMAC \
  -macopt "hexkey:${PSK_HEX}" | awk '{print $NF}')

curl -X POST http://<gateway-ip>:8080/ingest \
  -H "X-Device-Id: ${DEVICE_ID}" \
  -H "X-Device-Timestamp: ${TIMESTAMP}" \
  -H "X-Device-Signature: ${SIGNATURE}" \
  -d '{"value": 23.5}'
```

**HTTP with token (Bearer):**

```bash
curl -X POST http://<gateway-ip>:8080/ingest \
  -H "Authorization: Bearer shelly_kitchen:Gk8xP2mNvQ..." \
  -d '{"value": 23.5}'
```

**HTTP with PSK (Basic Auth):**

```bash
curl -X POST http://<gateway-ip>:8080/ingest \
  -u "shelly_kitchen:my_psk_string" \
  -d '{"value": 23.5}'
```

If the gateway returns `OK`, the device is provisioned and data is flowing.

---

## 3. Production (ATECC608B)

This path uses the hardware secure element for tamper-proof key storage.
The PSK never leaves the chip — authentication uses HMAC challenge-response.

### Step 1 — Provision the ATECC608B

Follow the 8-step process in `scripts/provision_atecc608b/`:

```bash
cd scripts/provision_atecc608b
./provision.sh
```

This builds and flashes the provisioning firmware.  Follow the interactive
prompts — **steps 3 and 5 are irreversible** (they permanently lock the chip).

See [ATECC608B_SECURITY.md](ATECC608B_SECURITY.md) for full details.

### Step 2 — Save the slot 4 HMAC key

During **step 4** (Generate Keys), the firmware prints:

```
Slot 4 HMAC key (SAVE THIS):
  a3b2f1c4d5e6f7081122334455667788aabbccddeeff00112233445566778899
```

**Copy this hex string immediately.**  After step 5 (Lock Data Zone), this key
can never be read back from the chip.

This 64-character hex string is the device's PSK.  It goes into the ingress
config as `psk_hex`.

Also save:
- **Slot 0 public key** — needed for payload signature verification and
  certificate generation
- **Slot 1 HMAC key** — needed for config OTA verification and Azure SAS tokens
- **Slot 5 HMAC key** — backup/rotation key
- **Slot 15 HMAC key** — needed for WiFi provisioning HMAC (save to
  `tests/system/.wifi_prov_key` for test automation)

Store these securely (password manager, vault, encrypted file).

### Step 3 — Create the device in Config-UI

Same as the development path — register `shelly_kitchen` with its label and
tags.

### Step 4 — Configure ingress auth

There are two PSK modes when using ATECC608B:

**Option A: ATECC slot (shared hardware key, recommended for single-key setups)**

In the Config-UI ingress editor, add the device, select **PSK** method, then
change **Key source** to **ATECC608B slot**.  Select slot 4 (primary) or 5
(backup).  No PSK field is needed — the key never leaves the chip.

```json
"shelly_kitchen": {
  "method": "psk",
  "atecc_slot": 4
}
```

All devices configured with `atecc_slot: 4` share the same hardware key.  The
firmware uses ATECC hardware HMAC — if the chip is unavailable, auth fails hard
(no silent fallback).

**Option B: Per-device software key (recommended for fleets with different PSKs)**

Paste the slot 4 hex key as `psk_hex`.  The firmware performs software HMAC
with the stored key bytes.  Each device can have a **different** PSK.

```json
"shelly_kitchen": {
  "method": "psk",
  "psk_hex": "a3b2f1c4d5e6f7081122334455667788aabbccddeeff00112233445566778899"
}
```

**Both modes can coexist on the same ingress** — some devices use ATECC slot,
others use per-device `psk_hex`.  This is the key advantage of the per-entry
routing.

### Step 5 — Push config and flash gateway firmware

Push the config via MQTT or serial (same as development path).

Then flash the main gateway firmware (not the provisioning firmware):

```bash
cd /path/to/iotesp32
idf.py build && idf.py -p /dev/ttyACM0 flash monitor
```

### Step 6 — Test with the HMAC tools

**HTTP:**

```bash
# Save the slot 4 key to a file
echo "a3b2f1c4d5e6f708..." > tests/system/.psk_key

# Compute HMAC for a timestamp
python3 tests/system/hmac_tool.py "$(date +%s)/ingest"
# Output: <64-char hex signature>
```

**MQTT Enhanced Auth:**

```bash
python3 tests/system/mqtt5_auth_client.py \
  --host <gateway-ip> \
  --port 1883 \
  --device-id shelly_kitchen \
  --key-file tests/system/.psk_key \
  --topic "gw/test/in" \
  --payload '{"value": 23.5}'
```

Expected output: `OK: Enhanced Auth succeeded for device 'shelly_kitchen'`

---

## 4. Auth Method Reference

| Method | Config value | When to use | Credential on wire |
|--------|-------------|-------------|-------------------|
| **PSK** | `"method": "psk"` | Production. Hardware HMAC (ATECC slot 4) or software HMAC. | HMAC signature (never the raw key) |
| **Token** | `"method": "token"` | Simple deployments, internal networks. | Cleartext in header/frame (use TLS!) |
| **Certificate** | `"method": "cert"` | mTLS deployments (HTTPS ingress). | X.509 client certificate |
| **None** | `"method": "none"` | Development, trusted networks, or allow-listing without credential check. | Nothing |

### Config fields per method

| Method | Required fields | Optional |
|--------|----------------|----------|
| psk | `psk` (string), `psk_hex` (hex bytes), **or** `atecc_slot` (4 or 5) | — |
| token | `token` (string) | — |
| cert | — (cert is provisioned on-device) | — |
| none | — | — |

**PSK key source options:**
- `psk` — human-readable string, used as-is for HMAC (software path)
- `psk_hex` — hex-encoded raw bytes, e.g. 64 hex chars for 32 bytes (software path)
- `atecc_slot` — ATECC608B hardware HMAC slot (4 = primary, 5 = backup). No
  `psk`/`psk_hex` needed; the key never leaves the chip. If the ATECC is
  unavailable at runtime, auth fails (no fallback).

If `atecc_slot` is set, it takes precedence over `psk`/`psk_hex`.

### mqtt_sub allow-list behavior

For `mqtt_sub` ingresses, the `auth` dict serves a dual purpose: it is also an
**allow-list**.  Only devices listed in the auth dict (even with `method: none`)
will be accepted.  Messages from unlisted devices go to the dead-letter queue.

```json
"auth": {
  "shelly_kitchen": { "method": "none" },
  "shelly_bedroom": { "method": "none" }
}
```

This allows `shelly_kitchen` and `shelly_bedroom` through, even without
credential verification (since `mqtt_sub` reads from an upstream broker and
can't verify sender credentials).

---

## 5. Protocol Examples

### 5.1. HTTP — HMAC-Signed Request

The client signs each request: `sig = HMAC-SHA256(psk, timestamp + request_uri)`

```bash
DEVICE_ID="shelly_kitchen"
PSK_HEX="a3b2f1c4..."
TS=$(date +%s)
URI="/ingest"

SIG=$(echo -n "${TS}${URI}" | openssl dgst -sha256 -mac HMAC \
  -macopt "hexkey:${PSK_HEX}" | awk '{print $NF}')

curl -X POST http://<gw>:8080/ingest \
  -H "X-Device-Id: ${DEVICE_ID}" \
  -H "X-Device-Timestamp: ${TS}" \
  -H "X-Device-Signature: ${SIG}" \
  -d '{"power_w": 142.5}'
```

### 5.2. HTTP — Bearer Token

```bash
curl -X POST http://<gw>:8080/ingest \
  -H "Authorization: Bearer shelly_kitchen:my_secret_token" \
  -d '{"power_w": 142.5}'
```

### 5.3. HTTP — Basic Auth (PSK as password)

```bash
curl -X POST http://<gw>:8080/ingest \
  -u "shelly_kitchen:my_psk_string" \
  -d '{"power_w": 142.5}'
```

### 5.4. TCP — HMAC-Signed Auth Frame

First frame must be a JSON auth object.  Subsequent frames are data.

```python
import socket, json, time, hmac, hashlib

PSK = bytes.fromhex("a3b2f1c4...")
ts = str(int(time.time()))
sig = hmac.new(PSK, ts.encode(), hashlib.sha256).hexdigest()

sock = socket.create_connection(("<gw>", 9000))
sock.sendall(json.dumps({"id": "shelly_kitchen", "ts": ts, "sig": sig}).encode())
time.sleep(0.1)
sock.sendall(b'{"power_w": 142.5}')
sock.close()
```

### 5.5. TCP — Legacy Token Auth

```python
sock = socket.create_connection(("<gw>", 9000))
sock.sendall(json.dumps({"id": "shelly_kitchen", "token": "my_token"}).encode())
time.sleep(0.1)
sock.sendall(b'{"power_w": 142.5}')
sock.close()
```

### 5.6. MQTT — Enhanced Auth (IOTGW-HMAC-SHA256)

Use the included test client:

```bash
python3 tests/system/mqtt5_auth_client.py \
  --host <gw> --port 1883 \
  --device-id shelly_kitchen \
  --key-file .psk_key \
  --topic "gw/data/in" \
  --payload '{"power_w": 142.5}'
```

The protocol:

```
Client                              Gateway
  |                                    |
  |--- CONNECT ---------------------->|  auth_method = "IOTGW-HMAC-SHA256"
  |    auth_data = device_id           |  auth_data   = device_id
  |                                    |
  |<-- AUTH (Continue) ----------------|  auth_data = 32-byte random challenge
  |                                    |
  |--- AUTH (Continue) -------------->|  auth_data = HMAC-SHA256(psk, challenge)
  |                                    |
  |<-- CONNACK (Success) -------------|
  |                                    |
  |--- PUBLISH ---------------------->|  Data flows
```

### 5.7. MQTT — Username/Password Fallback (MQTT 3.1.1)

For simple MQTT clients that don't support Enhanced Auth:

```bash
mosquitto_pub -h <gw> -p 1883 \
  -u "shelly_kitchen" -P "my_psk_string" \
  -t "gw/data/in" -m '{"power_w": 142.5}'
```

---

## 6. Certificate Auth (mTLS)

For maximum security, use mutual TLS on an HTTPS ingress.  The device presents
a client certificate during the TLS handshake, and the gateway verifies the
certificate's Common Name (CN) matches the device ID.

### Step 1 — Generate a device certificate

If using ATECC608B, the certificate binds to the slot 0 identity key:

```bash
# Save slot 0 public key coordinates (from provisioning step 4 or step 6)
echo 'X=0397629411B339F2E2...' > tests/system/.atecc_slot0_pubkey
echo 'Y=AA4D553948904FD1EA...' >> tests/system/.atecc_slot0_pubkey

# Generate certificate signed by mock CA
./tests/system/scripts/gen_slot8_cert.sh

# Write cert to ATECC slot 8
# (flash step7_write_cert, then at HEX> prompt):
cat tests/system/scripts/out/slot8_cert_hex.txt > /dev/ttyACM0
```

For software-only (no ATECC):

```bash
# Generate key pair and self-signed cert
openssl ecparam -genkey -name prime256v1 -noout -out device.key
openssl req -new -x509 -key device.key -out device.crt -days 365 \
  -subj "/CN=shelly_kitchen"
```

### Step 2 — Configure HTTPS ingress with mTLS

```json
{
  "type": "https_listen",
  "config": {
    "port": 8443,
    "uri": "/ingest",
    "use_atecc_cert": true,
    "mtls": true,
    "ca_cert": "<PEM contents of the CA that signed device certs>",
    "auth": {
      "shelly_kitchen": { "method": "cert" }
    }
  }
}
```

### Step 3 — Test

```bash
curl -X POST https://<gw>:8443/ingest \
  --cert device.crt --key device.key \
  --cacert gateway_ca.crt \
  -d '{"power_w": 142.5}'
```

The gateway will:
1. Verify the client cert against the configured CA
2. Extract the CN (`shelly_kitchen`) from the client cert
3. Check that the CN matches the device ID in the auth store
4. Accept the request

---

## 7. Credential Rotation

### Rotating a PSK or Token

1. Generate a new credential (`./scripts/gen_credentials.sh`)
2. Update the ingress auth entry in Config-UI with the new credential
3. Push the new config to the gateway (MQTT or serial)
4. Update the device/client with the new credential
5. Verify the device can authenticate with the new credential

The gateway applies the new config atomically — pipelines are reloaded in one
step.  There is a brief window (~1 second) during reload where connections may
be refused.

> **Tip:** ATECC slot 5 exists as a backup PSK HMAC key.  You can configure
> the new PSK on slot 5 and switch the config to reference the new key, then
> rotate the old slot 4 key on the next chip provisioning cycle.

### Rotating a Certificate

Certificates in ATECC slot 8 can be re-written at any time (the slot remains
writable even after data zone lock):

1. Generate a new certificate with `gen_slot8_cert.sh`
2. Flash `step7_write_cert` and write the new DER hex to the chip
3. Update the CA certificate in the HTTPS ingress config if the CA changed
4. Push the updated config

---

## 8. Troubleshooting

### "TCP auth failed" / HTTP 401 / CONNACK rejected

| Symptom | Likely cause | Fix |
|---------|-------------|-----|
| `TCP auth failed` in logs | PSK mismatch or wrong device ID | Verify `psk_hex` matches the key used by the client |
| HTTP 401 Unauthorized | Missing or wrong `Authorization` / `X-Device-*` headers | Check header format and credential value |
| HTTP 403 Forbidden | Device ID not found in auth store | Add the device to the ingress `auth` block |
| CONNACK rc=0x87 | MQTT Enhanced Auth HMAC mismatch | Verify `.psk_key` file matches the `psk_hex` in config |
| `Unknown device` | Device ID not in the auth dict | Add the device entry to the pipeline's auth block |

### "Pool exhausted" (HTTP 500)

The message pool is full.  Check that the egress is draining messages.  Increase
the pool size in Kconfig (`CONFIG_MSG_POOL_SIZE`) if needed.

### ATECC not detected

```
W (xxx) security_mgr: ATECC608B not found, using software fallback
```

This is normal in development.  The firmware continues with software-only
crypto.  In production, check I2C wiring (SDA=GPIO6, SCL=GPIO7, addr=0x60).

### Config push not applied

- **MQTT push:** Check that the gateway is subscribed to the config topic and
  that the HMAC matches (if HMAC verification is enabled via slot 1 key)
- **Serial push:** Ensure the baud rate is 115200 and the JSON is on a single
  line after `config set `

### HMAC verification fails despite correct key

- Ensure you're using `psk_hex` (hex-encoded raw bytes), not `psk` (string),
  when the key came from ATECC provisioning
- `psk` treats the value as a UTF-8 string; `psk_hex` hex-decodes it to raw
  bytes.  A 32-byte key from `openssl rand -hex 32` should use `psk_hex`.
- Double-check for trailing whitespace or newlines in the key

### Device shows in registry but auth fails

The device registry (identity/metadata) is separate from ingress auth
(credentials).  A device can exist in the `devices` array without having
credentials in any ingress `auth` block.  Make sure the device is added to
the specific pipeline's ingress auth.

---

## Files Reference

| File | Purpose |
|------|---------|
| `scripts/gen_credentials.sh` | Generate random PSK and token credentials |
| `scripts/provision_atecc608b/provision.sh` | ATECC608B 8-step provisioning |
| `tests/system/hmac_tool.py` | Compute HMAC-SHA256 for testing |
| `tests/system/mqtt5_auth_client.py` | MQTT 5.0 Enhanced Auth test client |
| `tests/system/scripts/gen_slot8_cert.sh` | Generate device cert for ATECC slot 8 |
| `docs/ATECC608B_SECURITY.md` | Full ATECC security architecture reference |
| `demo_config.json` | Working example configuration |
