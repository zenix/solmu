# Secure Boot V2 & Flash Encryption — Production Readiness Guide

This guide covers enabling ESP32-C6 Secure Boot V2 and flash encryption for the IoT Edge Gateway. These are **complementary** to the existing ATECC608B OTA signature verification — secure boot protects the boot chain, while ATECC OTA verification protects runtime firmware updates.

> **WARNING**: Several steps in this guide burn eFuses and are **PERMANENT and IRREVERSIBLE**. Test on a spare device first.

## 1. Overview

### Secure Boot V2
- Verifies firmware signature on every boot using ECDSA-256
- Prevents loading unauthorized firmware via serial flash or corrupted OTA
- Key stored in eFuse (one-time programmable)

### Flash Encryption
- Encrypts flash contents at rest using AES-256-XTS
- Prevents reading firmware, NVS data, and credentials from physical flash access
- Combined with NVS encryption, protects WiFi passwords, MQTT configs, etc.

### What they protect against
| Threat | Secure Boot | Flash Encryption |
|--------|:-----------:|:----------------:|
| Unauthorized firmware via serial | ✓ | |
| Firmware readback / reverse engineering | | ✓ |
| NVS credential extraction | | ✓ |
| Boot chain tampering | ✓ | |
| Cold boot / JTAG attacks | ✓ | ✓ |

## 2. Prerequisites

- **Spare ESP32-C6 device** for initial testing (do NOT use production devices first)
- **Key backup plan** — signing key loss = bricked devices
- ESP-IDF v5.5.3 or later
- `espsecure.py` (included with ESP-IDF)

## 3. Key Generation

### Secure Boot Signing Key

```bash
mkdir -p keys/
espsecure.py generate_signing_key --version 2 --scheme ecdsa256 keys/secure_boot_signing_key.pem
```

**CRITICAL**: Back up `secure_boot_signing_key.pem` securely (offline, encrypted). Losing this key means you can never sign new firmware for devices provisioned with it.

### Flash Encryption Key (auto-generated)

Flash encryption keys are generated automatically by the hardware on first boot (recommended). Alternatively, you can pre-generate and burn them manually for fleet management — see ESP-IDF docs.

## 4. sdkconfig Changes

### Development Mode (allows reflashing — use for testing)

Add to `sdkconfig.defaults` or set via `idf.py menuconfig`:

```
# Secure Boot V2
CONFIG_SECURE_BOOT=y
CONFIG_SECURE_BOOT_V2_ENABLED=y
CONFIG_SECURE_SIGNED_APPS_ECDSA_V2_SCHEME=y
CONFIG_SECURE_BOOT_SIGNING_KEY="keys/secure_boot_signing_key.pem"

# Allow JTAG during development
CONFIG_SECURE_BOOT_ALLOW_JTAG=y

# Flash Encryption — Development mode (allows reflashing via serial)
CONFIG_SECURE_FLASH_ENC_ENABLED=y
CONFIG_SECURE_FLASH_ENCRYPTION_MODE_DEVELOPMENT=y

# NVS Encryption (protects WiFi creds, config, etc.)
CONFIG_NVS_ENCRYPTION=y
```

### Release Mode (PERMANENT — serial flash disabled forever)

Only switch to Release mode when you are confident in your OTA pipeline:

```
CONFIG_SECURE_FLASH_ENCRYPTION_MODE_RELEASE=y
# CONFIG_SECURE_BOOT_ALLOW_JTAG is not set
```

> **WARNING**: Release mode burns eFuses that permanently disable serial flashing. The device can only be updated via OTA after this point.

## 5. Partition Table Update

NVS encryption requires an `nvs_keys` partition to store the encryption keys. Add to your partition table CSV:

```
# Name,         Type, SubType, Offset,  Size
nvs_keys,       data, nvs_keys, 0x12000, 0x1000
```

Ensure this doesn't overlap with existing partitions. Current layout reference:
- NVS: `0x9000` (24KB)
- `nvs_keys`: `0x12000` (4KB) — **new**
- Adjust subsequent partition offsets if needed

## 6. Build Flow Changes

### Signed builds

With secure boot enabled, `idf.py build` automatically signs the firmware using the configured signing key. No separate signing step needed.

### Encrypted flash (Development mode)

```bash
# First flash (provisions secure boot + flash encryption):
idf.py -p /dev/ttyACM0 encrypted-flash monitor

# Subsequent flashes (Development mode only):
idf.py -p /dev/ttyACM0 encrypted-flash
```

### NVS partition flash (encrypted)

When flash encryption is active, NVS must be written encrypted:

```bash
# Generate NVS image (same as today)
python3 $IDF_PATH/components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py \
    generate nvs.csv nvs.bin 24576

# Flash with encryption
esptool.py -p /dev/ttyACM0 write_flash --encrypt 0x9000 nvs.bin
```

## 7. eFuse Provisioning (First Boot)

On first `encrypted-flash`, the ESP32-C6 will:

1. Generate and burn the flash encryption key into eFuses
2. Encrypt the flash contents
3. Burn the secure boot key digest into eFuses
4. Set `SECURE_BOOT_EN` eFuse

**This is automatic** — the bootloader handles it on first boot with the config options above.

### Verify eFuse state

```bash
espefuse.py -p /dev/ttyACM0 summary
```

Key eFuses to check:
- `SECURE_BOOT_EN` — should be 1
- `SPI_BOOT_CRYPT_CNT` — should be set (odd number of bits = encryption on)
- `JTAG_DISABLE` — 0 in Development, 1 in Release

## 8. System Test Implications

When flash encryption is enabled on the test device:

### NVS flashing
Replace `esptool.py write_flash` with `esptool.py write_flash --encrypt` in:
- `common.sh` → `flash_nvs_partition()`
- `common_runner.sh` → `flash_wifi_nvs()`
- `run-e2e.sh` → `provision_device()`

### Firmware flashing
Use `idf.py encrypted-flash` instead of `idf.py flash` in:
- `common_runner.sh` → `flash_firmware()`

### Recommended approach
Add a `FLASH_ENCRYPTED` environment variable:
```bash
if [ "${FLASH_ENCRYPTED:-0}" = "1" ]; then
    FLASH_ENCRYPT_FLAG="--encrypt"
else
    FLASH_ENCRYPT_FLAG=""
fi
esptool.py -p "$DEVICE_PORT" write_flash $FLASH_ENCRYPT_FLAG 0x9000 "$nvs_bin"
```

## 9. Production Checklist

- [ ] Generate and securely back up the signing key (offline, encrypted storage)
- [ ] Test full Development mode flow on a spare device
- [ ] Verify OTA updates work with signed firmware
- [ ] Verify NVS encryption doesn't break config OTA or WiFi provisioning
- [ ] Test rollback scenario (flash older signed firmware via OTA)
- [ ] Switch one device to Release mode, verify OTA still works
- [ ] Document key custody and rotation procedures
- [ ] Update CI/CD pipeline to use signing key for release builds

## 10. Interaction with Existing ATECC OTA Verification

The gateway has multiple security layers that are **complementary**, not redundant:

| Layer | Protects | Mechanism |
|-------|----------|-----------|
| **Secure Boot V2** | Boot chain integrity | eFuse ECDSA key verifies bootloader + app |
| **Flash Encryption** | Flash contents at rest | AES-256-XTS, key in eFuse |
| **ATECC Slot 10** | OTA firmware updates | Rotatable ECDSA key for OTA signature |
| **ATECC Slot 1** | Config/Model OTA | HMAC-SHA256 authentication |
| **ATECC Slot 15** | WiFi credential changes | HMAC-SHA256 challenge/response |
| **NVS Encryption** | Stored credentials | AES encryption of NVS partition |

Secure boot protects the **initial boot path** (bootloader → app). ATECC OTA verification protects **runtime updates** (firmware/config/model). Together they form a complete chain of trust from power-on through the device lifecycle.

### Key difference from ATECC OTA keys
- Secure boot key is burned into eFuses — **not rotatable** (unlike ATECC slot 10)
- If the secure boot key is compromised, devices must be physically replaced
- ATECC OTA keys can be rotated via authenticated OTA updates
