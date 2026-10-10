# ATECC608B Provisioning Guide

Step-by-step instructions for provisioning the ATECC608B (TrustCustom) secure
element on the SOLMU gateway. This is a **one-time, irreversible process** —
once the config and data zones are locked, slot permissions and secret keys can
never be changed.

> **Practise on a spare chip first.** Locking the config and data zones is
> permanent; Microchip's own documentation warns that a locked device cannot
> be reconfigured. A mistake here costs you the chip (or the whole board, if
> the chip is soldered on).

> **See also:**
> - [ATECC608B_SECURITY.md](ATECC608B_SECURITY.md) — security architecture and
>   slot usage in the gateway firmware
> - [DEVICE_PROVISIONING.md](DEVICE_PROVISIONING.md) — device credential setup
>   (software-only and hardware paths)

---

## Table of Contents

1. [Prerequisites](#1-prerequisites)
2. [Hardware Setup](#2-hardware-setup)
3. [Slot Allocation](#3-slot-allocation)
4. [Config Zone Layout](#4-config-zone-layout)
5. [Provisioning Workflow](#5-provisioning-workflow)
6. [Step-by-Step Instructions](#6-step-by-step-instructions)
7. [Monolithic Mode](#7-monolithic-mode)
8. [Verification (Step 6 Tests)](#8-verification-step-6-tests)
9. [Writing a Device Certificate (Step 7)](#9-writing-a-device-certificate-step-7)
10. [Writing the OTA Verification Key (Step 8)](#10-writing-the-ota-verification-key-step-8)
11. [Troubleshooting](#11-troubleshooting)
12. [Files Reference](#12-files-reference)

---

## 1. Prerequisites

| Requirement | Notes |
|-------------|-------|
| ESP32-C6-DevKitC-1 | With ATECC608B wired on I2C |
| ATECC608B TrustCustom | Unprovisioned (both zones unlocked) |
| ESP-IDF v5.4+ | Tested with v5.5.3 |
| esp-cryptoauthlib | v3.7.9~1 (managed component, auto-downloaded) |
| Serial terminal | `idf.py monitor` or any 115200-baud terminal |
| Safe storage | For saving key material printed during step 4 |

---

## 2. Hardware Setup

| Parameter | Value |
|-----------|-------|
| Chip | ATECC608B TrustCustom |
| Interface | I2C |
| SDA | GPIO 6 |
| SCL | GPIO 7 |
| I2C Address | 0x60 (7-bit) / 0xC0 (8-bit) |
| Bus | 0 |
| Baud rate | 100 kHz |
| Wake delay | 1500 us |
| RX retries | 20 |

Connect the ATECC608B to the ESP32-C6 I2C bus with 4.7k pull-ups on SDA and SCL.
The chip's VCC range is 2.0–5.5V; use 3.3V from the DevKit.

---

## 3. Slot Allocation

All 16 slots are configured during provisioning. Secret slots are permanently
locked; public/data slots remain writable for certificate and key rotation.

| Slot | Define | Key Type | Purpose | After Lock |
|------|--------|----------|---------|------------|
| 0 | `ATECC_SLOT_IDENTITY_KEY` | ECC P-256 private | Identity ECDSA signing | Secret, sign-only |
| 1 | `ATECC_SLOT_CONFIG_HMAC` | SHA/HMAC (32 B) | Config auth, Azure SAS | Secret, HMAC-only |
| 2 | `ATECC_SLOT_FW_SIGN_PUBKEY` | ECC P-256 public | FW signature verify | Writable |
| 3 | `ATECC_SLOT_EPHEMERAL_TLS` | ECC P-256 private | Ephemeral TLS / ECDH | Secret, sign-only |
| 4 | `ATECC_SLOT_PSK_HMAC_0` | SHA/HMAC (32 B) | PSK device auth (primary) | Secret, HMAC-only |
| 5 | `ATECC_SLOT_PSK_HMAC_1` | SHA/HMAC (32 B) | PSK device auth (backup) | Secret, HMAC-only |
| 6 | `ATECC_SLOT_CRED_AES` | AES-128 | Credential encryption | Secret, AES-only |
| 7 | `ATECC_SLOT_CRED_AES_ROTATE` | AES-128 | AES key rotation / 2nd domain | Secret, AES-only |
| 8 | `ATECC_SLOT_GW_CERTIFICATE` | Data blob (416 B) | Device X.509 certificate | **Always writable** |
| 9 | `ATECC_SLOT_SIGNER_CA_CERT` | Data blob | Signer CA certificate | Writable |
| 10 | `ATECC_SLOT_OTA_VERIFY_KEY` | ECC P-256 public | OTA signature verify | Writable |
| 11 | `ATECC_SLOT_ROOT_CA_CERT` | Data blob | Root CA / general | Writable |
| 12 | — | Data blob | General purpose | Writable |
| 13 | `ATECC_SLOT_KDF_MASTER` | SHA/HMAC (32 B) | KDF master key | Secret, HMAC-only |
| 14 | — | Data blob | General purpose | Writable |
| 15 | `ATECC_SLOT_FUTURE_AUTH` | SHA/HMAC (32 B) | Future auth (reserved) | Secret, HMAC-only |

Slot defines are in `components/gateway_security/include/security_mgr.h`.

---

## 4. Config Zone Layout

The provisioning firmware writes three regions of the 128-byte config zone:

### SlotConfig (bytes 20–51)

Two bytes per slot controlling read/write permissions and secret flags.

| Slot | Bytes | Meaning |
|------|-------|---------|
| 0 | `0x83 0x20` | ECC private — ExtSig, IntSig, IsSecret |
| 1 | `0x80 0xB0` | HMAC — IsSecret, WriteConfig=Never |
| 2 | `0x00 0x00` | Public — not secret, always writable |
| 3 | `0x87 0x20` | ECC private — ExtSig, IntSig, ECDH, IsSecret |
| 4 | `0x80 0xB0` | HMAC — IsSecret, WriteConfig=Never |
| 5 | `0x80 0xB0` | HMAC — IsSecret, WriteConfig=Never |
| 6 | `0x80 0xA0` | AES-128 — IsSecret, WriteConfig=Never |
| 7 | `0x80 0xA0` | AES-128 — IsSecret, WriteConfig=Never |
| 8–12 | `0x00 0x00` | Data — not secret, always writable |
| 13 | `0x80 0xB0` | HMAC — IsSecret, WriteConfig=Never |
| 14 | `0x00 0x00` | Data — not secret, always writable |
| 15 | `0x80 0xB0` | HMAC — IsSecret, WriteConfig=Never |

### KeyConfig (bytes 96–127)

Two bytes per slot specifying key type and capabilities.

| Slot | Bytes | Key Type |
|------|-------|----------|
| 0 | `0x33 0x00` | P-256 private (Private=1, PubInfo=1) |
| 1 | `0x3C 0x00` | SHA/HMAC |
| 2 | `0x32 0x00` | P-256 public (PubInfo=1) |
| 3 | `0x33 0x00` | P-256 private (Private=1, PubInfo=1) |
| 4–5 | `0x3C 0x00` | SHA/HMAC |
| 6–7 | `0x38 0x00` | AES-128 |
| 8–9 | `0x3C 0x00` | SHA/HMAC (data blob) |
| 10 | `0x32 0x00` | P-256 public (PubInfo=1) |
| 11–15 | `0x3C 0x00` | SHA/HMAC (data blob) |

### Other Config Bytes

| Byte | Field | Value | Purpose |
|------|-------|-------|---------|
| 13 | AES_Enable | bit 0 = 1 | Enable AES engine (required for slots 6, 7) |
| 19 | ChipMode | bit 2 = 1 | WDG_LONG — extend watchdog from ~1.3s to ~13s |
| 90 | ChipOptions | bit 2 = 1 | KDF_AES_EN — enable KDF-AES mode for slot 13 |

---

## 5. Provisioning Workflow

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

| Step | Reversible? | Confirmation Required? |
|------|-------------|------------------------|
| 1 — Read Info | Read-only | No |
| 2 — Write Config | Yes (until step 3) | No |
| 3 — Lock Config | **IRREVERSIBLE** | Type `LOCK CONFIG` |
| 4 — Generate Keys | Yes (until step 5) | No |
| 5 — Lock Data | **IRREVERSIBLE** | Type `LOCK DATA` |
| 6 — Verify | Read-only | No |
| 7 — Write Certificate | Re-runnable anytime | No |
| 8 — Write OTA Key | Re-runnable anytime | No |

---

## 6. Step-by-Step Instructions

### Prerequisites

Source ESP-IDF and connect your device:

```bash
source ~/.espressif/v5.5.3/esp-idf/export.sh
export DEVICE_PORT=/dev/ttyACM0   # adjust for your board
```

### Using flash_step.sh

The helper script builds, flashes, and opens the serial monitor for each step:

```bash
cd iotesp32/scripts/provision_atecc608b
./flash_step.sh 1    # Read chip info (safe, read-only)
```

### Step 1 — Read Chip Info

```bash
./flash_step.sh 1
```

Verify in the output:
- Chip type is ATECC608B (revision byte [2] = 0x03)
- Config zone: **UNLOCKED**
- Data zone: **UNLOCKED**
- AES_Enable (byte 13): `[OK: AES enabled]`

If AES is disabled (0x00), step 2 will attempt to enable it.

### Step 2 — Write Config Zone

```bash
./flash_step.sh 2
```

This writes SlotConfig (bytes 20–51), KeyConfig (bytes 96–127), sets WDG_LONG
(byte 19), and enables KDF_AES_EN (byte 90). It also verifies AES_Enable
(byte 13) and sets it if needed.

The firmware reads back the config zone and compares — look for:
```
Config zone written and verified OK.
```

**After this step, run step 1 again to double-check the full config dump.**

### Step 3 — Lock Config Zone (IRREVERSIBLE)

```bash
./flash_step.sh 3
```

> **WARNING:** This permanently locks the slot configuration. After this,
> SlotConfig and KeyConfig can **never** be changed.

When prompted, type exactly: `LOCK CONFIG`

Verify: `Config zone locked successfully.`

### Step 4 — Generate Keys

```bash
./flash_step.sh 4
```

This step generates and writes keys to all secret slots:

| Slot | Key Type | Source | Printed? |
|------|----------|--------|----------|
| 0 | ECC P-256 | `atcab_genkey()` | Public key only |
| 3 | ECC P-256 | `atcab_genkey()` | Public key only |
| 1 | HMAC (32 B) | ESP32 TRNG | **Yes — SAVE THIS** |
| 4 | HMAC (32 B) | ESP32 TRNG | **Yes — SAVE THIS** |
| 5 | HMAC (32 B) | ESP32 TRNG | **Yes — SAVE THIS** |
| 6 | AES-128 | ESP32 TRNG | No (stays on chip) |
| 7 | AES-128 | ATECC TRNG | No (stays on chip) |
| 13 | HMAC (32 B) | ATECC TRNG | **Yes — SAVE THIS** |
| 15 | HMAC (32 B) | ATECC TRNG | **Yes — SAVE THIS** |

> **CRITICAL:** Copy the entire serial output and save it securely. After
> step 5, HMAC keys in slots 1, 4, 5, 13, 15 can **never** be read back from
> the chip. The slot 0 and 3 public keys can be recovered later, but it is
> good practice to save them now.

### Step 5 — Lock Data Zone (IRREVERSIBLE)

```bash
./flash_step.sh 5
```

> **WARNING:** This permanently locks all secret slots. Keys in slots
> 0, 1, 3, 4, 5, 6, 7, 13, 15 can never be read or overwritten.
> Writable slots (2, 8, 9, 10, 11, 12, 14) remain writable.

When prompted, type exactly: `LOCK DATA`

Verify: `Data zone locked successfully.`

### Step 6 — Verify Provisioning

```bash
./flash_step.sh 6
```

Runs 14 automated tests covering every provisioned slot. See
[Section 8](#8-verification-step-6-tests) for the full test list.

Expected output:
```
Results: 14 PASS, 0 FAIL

PROVISIONING VERIFIED SUCCESSFULLY.
You can now flash the gateway firmware.
```

### Step 7 — Write Device Certificate (Optional)

```bash
./flash_step.sh 7
```

See [Section 9](#9-writing-a-device-certificate-step-7) for details.

### Step 8 — Write OTA Verification Key (Optional)

```bash
./flash_step.sh 8
```

See [Section 10](#10-writing-the-ota-verification-key-step-8) for details.

---

## 7. Monolithic Mode

For single-pass provisioning without switching firmware between steps, use the
monolithic provisioning firmware:

```bash
cd iotesp32/scripts/provision_atecc608b
./provision.sh
```

Or manually:

```bash
idf.py set-target esp32c6
idf.py build
idf.py -p $DEVICE_PORT flash monitor
```

The firmware runs phases 1–6 sequentially with the same confirmation prompts.
Follow the serial output — it will ask you to type `LOCK CONFIG` and
`LOCK DATA` at the appropriate points.

---

## 8. Verification (Step 6 Tests)

Step 6 runs 14 non-destructive tests. All require both zones locked.

| # | Test | Slot | What It Proves |
|---|------|------|----------------|
| 1 | ECDSA sign | 0 | Identity key can sign |
| 2 | ECDSA verify | 0 | Signature is valid (public key matches) |
| 3 | HMAC-SHA256 | 1 | Config HMAC key works |
| 4 | HMAC-SHA256 | 4 | PSK primary key works |
| 5 | HMAC consistency | 4 | Same input produces same HMAC (key is stable) |
| 6 | Read public key | 0 | Public key is readable |
| 7 | HMAC-SHA256 | 5 | PSK backup key works |
| 8 | ECDSA sign | 3 | Ephemeral TLS key can sign |
| 9 | AES-GCM roundtrip | 6 | Credential encryption key works (encrypt + decrypt + verify) |
| 10 | AES-GCM roundtrip | 7 | AES rotation key works |
| 11 | HMAC-SHA256 | 13 | KDF master key works |
| 12 | HMAC-SHA256 | 15 | Future auth key works |
| 13 | Counter increment | 0 | Monotonic counter works (count_after == count_before + 1) |
| 14 | RNG quality | — | `atcab_random()` output is not all-FF or all-00 |

---

## 9. Writing a Device Certificate (Step 7)

Step 7 writes a DER-encoded X.509 certificate to slot 8 (max 416 bytes). This
step can be re-run at any time — slot 8 is always writable, even after data
zone lock.

### Generate the Certificate

You need the slot 0 public key (printed in step 4 output, or displayed by
step 7 itself). Convert it to PEM format and generate a certificate using your
CA (openssl, step-ca, etc.):

```bash
# Example with openssl (self-signed for testing)
openssl req -new -x509 -key device_key.pem -out device_cert.pem -days 365
openssl x509 -in device_cert.pem -outform DER -out device_cert.der
```

### Write the Certificate

1. Flash step 7: `./flash_step.sh 7`
2. The firmware prints the slot 0 public key and current slot 8 contents
3. Convert DER to hex: `xxd -p device_cert.der | tr -d '\n'`
4. Paste the hex string at the `HEX>` prompt
5. Press Enter

The firmware validates, writes, and reads back the certificate for verification.

### Size Limit

Slot 8 holds 416 bytes (13 blocks of 32 bytes). Typical self-signed ECC
certificates are 300–400 bytes DER. If your certificate exceeds 416 bytes,
use a shorter subject name or fewer extensions.

---

## 10. Writing the OTA Verification Key (Step 8)

Step 8 writes a P-256 public key to slot 10 for firmware OTA signature verification. This step can be re-run at any time — slot 10 is always writable, even after the data zone is locked.

### Generate the Key

Use the helper script to generate the ECC key pair:

```bash
cd iotesp32/scripts/provision_atecc608b
./generate_ota_key.sh
```

This generates `ota_key.pem` and `ota_pub.pem`, and prints the uncompressed 64-byte public key in hex format. Keep `ota_key.pem` secure, as it is required to sign firmware updates.

### Write the Key

1. Flash step 8: `./flash_step.sh 8`
2. Paste the 128-hex-character public key when prompted at `HEX> `
3. Press Enter

The firmware will write the key to slot 10 and verify it by reading it back.

---

## 11. Troubleshooting

### `atcab_init` fails with 0xF4 (ATCA_TOO_MANY_COMM_RETRIES)

- Check I2C wiring (SDA=GPIO6, SCL=GPIO7)
- Verify pull-up resistors (4.7k to 3.3V)
- Confirm chip address is 0xC0 (TrustCustom default)

### Config zone already locked

If step 2 reports "Config zone is already LOCKED":
- You already ran step 3 — this is expected
- Run step 1 to verify the config is correct
- If the config is wrong, the chip cannot be re-provisioned

### Data zone already locked

If step 4 reports "Data zone is already LOCKED":
- You already ran step 5 — keys are already provisioned
- Run step 6 to verify everything works
- If keys are wrong, the chip must be replaced

### AES-GCM test fails (step 6, tests 9–10)

- Verify AES_Enable (byte 13) is set — run step 1 and check
- If AES_Enable is 0x00, the chip was locked without it — **cannot be fixed**
- Verify KeyConfig for slots 6 and 7 is `0x38 0x00` (KeyType=AES)

### HMAC test fails for slot 13 or 15

- These slots were added in the updated provisioning
- If the chip was provisioned with an older firmware, these slots may be empty
- Run step 1 to check KeyConfig for slots 13 and 15

### Step 3 or 5 — typed confirmation not accepted

- Type exactly `LOCK CONFIG` or `LOCK DATA` (case-sensitive, no extra spaces)
- Serial terminal must send CR or LF on Enter
- Disable local echo if you see doubled characters

---

## 12. Files Reference

| File | Purpose |
|------|---------|
| `scripts/provision_atecc608b/flash_step.sh` | Build + flash individual steps |
| `scripts/provision_atecc608b/provision.sh` | Build + flash monolithic firmware |
| `scripts/provision_atecc608b/step1_read_info/` | Read chip info (diagnostic) |
| `scripts/provision_atecc608b/step2_write_config/` | Write SlotConfig + KeyConfig |
| `scripts/provision_atecc608b/step3_lock_config/` | Lock config zone |
| `scripts/provision_atecc608b/step4_generate_keys/` | Generate ECC + write HMAC + AES keys |
| `scripts/provision_atecc608b/step5_lock_data/` | Lock data zone |
| `scripts/provision_atecc608b/step6_verify/` | Verify all 14 tests |
| `scripts/provision_atecc608b/step7_write_cert/` | Write X.509 cert to slot 8 |
| `scripts/provision_atecc608b/step8_write_ota_key/` | Write OTA verification public key to slot 10 |
| `scripts/provision_atecc608b/main/provision_main.c` | Monolithic (all phases) |
| `components/gateway_security/include/security_mgr.h` | Slot define constants |
| `docs/ATECC608B_SECURITY.md` | Security architecture |
| `docs/DEVICE_PROVISIONING.md` | Device credential setup |
