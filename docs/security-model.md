# Security model

This page covers what SOLMU protects, how, and where the gaps are. The
slot-by-slot details are in
[firmware/docs/ATECC608B_SECURITY.md](../firmware/docs/ATECC608B_SECURITY.md).
Publishing the design does not weaken it, because its security rests on keys
held in hardware, not on keeping the design secret.

## Assets and threats

**What it protects:**

- Device credentials: Wi-Fi, broker and cloud keys.
- The integrity of the configuration, ML models and firmware the device runs.
- The authenticity of data the device sends.

**Who it defends against:**

- An attacker on the same network or broker who can send or modify traffic.
  **Replay is not fully covered**: see [Known limitations](#known-limitations).
- Someone with brief physical access who reads out flash.

**Out of scope:**

- Invasive attacks on the secure element itself.
- A compromised build machine.
- A compromised portal host. See [Known limitations](#known-limitations): the
  portal holds signing keys.

## Two modes

### Secured: ATECC608B fitted and provisioned

This is the SOLMU board, or any ESP32-C6 with an ATECC608B on I2C (GPIO 6/7,
address 0x60).

| Function | Mechanism | ATECC slot |
|---|---|---|
| Device identity, payload signing | ECDSA P-256; the private key is generated on the chip and never leaves it | 0 |
| Config and model OTA | HMAC-SHA256 over the payload. The version counter is **not** covered by the HMAC, so replay is possible | 1 |
| Firmware OTA | ECDSA signature checked against the provisioned public key | 10 |
| Credential encryption at rest | AES-128-GCM in the chip, with a rotation slot | 6 / 7 |
| Key derivation | HMAC-KDF master key | 13 |
| Device-to-gateway auth (HTTP/TCP/MQTT ingress) | HMAC with pre-shared keys | 4 / 5 |
| Wi-Fi credential changes | HMAC challenge/response; factory reset needs a physical button hold | 15 |
| mTLS to AWS IoT / GCP | Device certificate on the chip | 8 |

Provisioning the chip is a **one-time, irreversible** process. See
[ATECC608B_PROVISIONING.md](../firmware/docs/ATECC608B_PROVISIONING.md), and
practise on a spare chip first. Secure boot and flash encryption are
documented in [SECURE_BOOT.md](../firmware/docs/SECURE_BOOT.md), which also
involves burning eFuses permanently.

### Insecure development mode: no secure element

This is the `devkit` build profile (`./build.sh --devkit`, which sets
`CONFIG_CRYPTO_STORE_DEV_MODE_FALLBACK=y`). It exists so you can try SOLMU on
a stock DevKit.

**What you give up:**

- **Credential encryption uses a fixed all-zero key.** Anyone with the
  firmware image or a flash dump can decrypt the stored credentials.
- **Config and model OTA over MQTT are disabled.** Without the chip there is
  no key to verify them with. Use the serial console or the portal's serial
  push instead.
- **Firmware OTA is not verified.** If you configure an `ota_broker`, the code
  accepts unsigned images from anyone who can publish to that broker. Leave `ota_broker`
  unset in dev mode.
- **No device identity, no payload signing, no Wi-Fi change protection.**

Never deploy a device built with the `devkit` profile.

## Known limitations

The current list is in [SECURITY.md](../SECURITY.md#known-limitations). The
most important items:

- **The portal has no authentication** and returns stored credentials in
  plaintext. Keep it on localhost or an isolated network.
- **The portal's database holds per-device HMAC keys.** Compromising the
  portal host therefore means being able to sign configs for every device.
- **Signed config and model updates can be replayed**, because the version
  number is not signed.
- **Firmware OTA writes before it verifies.** A bad image never runs, but it
  overwrites the inactive slot. Old signed firmware is also accepted.

## Reporting

Report vulnerabilities privately, as described in [SECURITY.md](../SECURITY.md).
