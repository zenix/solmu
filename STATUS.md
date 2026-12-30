# Project status

**Parked on 2026-12-30, with no release made.** The repository is complete
enough to read, build and pick up again, but it has known problems that should
be fixed before anyone deploys it or makes a release. The maintainer plans no
further work, but pull requests are welcome.

## What this is

SOLMU is an ESP32-C6 edge gateway: firmware, a control portal and a KiCad
board. This monorepo was assembled on 2026-10-10 from three private projects,
with fresh history. Start with [README.md](README.md).

| Part | Imported from |
|---|---|
| `firmware/` | `iotesp32` at `aac4659` |
| `portal/` | `config-ui` at `8e6929a` |
| `hardware/rev-a/` | `esp32c6-iot-sensor-v2` (KiCad) |

The maintainer has confirmed that none of the code came from client work.

The import commit message has the first two hashes swapped. This table is
correct. Neither source repo had newer commits on 2026-12-30.

## Checked on 2026-12-30

- Both firmware profiles build with ESP-IDF v5.5.3.
- The portal frontend type-checks and builds, and the backend imports.
- gitleaks finds nothing in this repo (with the allowlist in `.gitleaks.toml`),
  and REUSE lint passes.
- `pip-audit` finds nothing in the backend requirements.
- The zipped Gerbers match the individual files.

The `hygiene` workflow (secret scan and license check) passes on GitHub.

Not checked: anything on hardware, the portal browser tests, and the other
GitHub workflows.

## Known problems

Found by code review, not reproduced on a board. The other documents were
corrected to match on 2026-12-30; the code was not changed.

### Fix before any release

1. **Signed config and model updates can be replayed.** The HMAC does not
   cover the version number. Anyone who can publish to the broker can resend
   an old signed update with a higher version, or use a very high version to
   block later updates. Fixing it changes the firmware, portal, scripts and tests together.
   Code: `firmware/components/gateway_ota/ota_config.c`, `ota_model.c`.
2. **Firmware OTA over MQTT fails in the shipped profiles.**
   `ota_firmware.c` configures no server verification, so ESP-IDF refuses to
   start the download. The system-test build hides this with
   `CONFIG_ESP_HTTPS_OTA_ALLOW_HTTP=y`.
3. **The portal uses Next.js 14.2.35, which has known critical
   vulnerabilities.** `npm audit` offers only a major upgrade (16.5.3).

### Fix before asking anyone to try it

4. **A DevKit cannot load a config with stages.** The console takes 255
   characters, and a one-filter pipeline needs about 330. The portal's serial push sends the same
   command, so it has the same limit.
5. **Firmware release zips lack the full license notices** for esp_wireguard
   (BSD-3-Clause) and yxml (MIT).
6. **The release workflow skips the checks.** A tag publishes the portal
   images as `latest` without the portal tests or secret scan, even while the
   GitHub release is a draft.

### Smaller

7. Models pushed over HTTP carry no version, so old ones are accepted.
8. Firmware is marked valid at the start of boot, so automatic rollback does
   not catch later failures.
9. Old signed firmware is accepted; there is no downgrade protection.
10. `ota_firmware.c` skips signature verification with only a warning if the
    update partition lookup fails. It should refuse.
11. The gitleaks allowlist excludes every system test script.
12. "IoT Edge Gateway" remains in the boot log, `status` and the portal, and
    `ST064_ble_scan_ruuvi.sh` contains a hard-coded RuuviTag address.

## Open questions for the maintainer

- Erratum E1 (brownout): the cause is identified (R7 should be 13 kΩ, not
  18 kΩ), but no test with the new value is recorded.
- Erratum E2 (USB back-drive): planned fix.
- Board photos.
- The AP2112 and ESP32-C6 module part models embedded in the KiCad files are
  believed to be from Ultra Librarian. Its terms do not clearly allow publishing
  them in an open design. See `hardware/README.md`.
