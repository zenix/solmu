# Security policy

## Reporting a vulnerability

Please **do not open a public issue** for security problems. Report them
privately through GitHub's
[private vulnerability reporting](https://github.com/zenix/solmu/security/advisories/new)
("Report a vulnerability" on the Security tab).

**SOLMU is parked and unmaintained** (see [STATUS.md](STATUS.md)). Reports may
go unanswered, and the maintainer plans no fixes. Pull requests for the known
limitations below are welcome.

## Supported versions

No version is supported.

## Known limitations

SOLMU is a reference design. These limitations are known and **not yet
fixed**. Treat them as part of the threat model before you deploy anything. A
fuller explanation is in [docs/security-model.md](docs/security-model.md).

### Portal (control UI)

1. **No authentication or authorization.** Every API endpoint and UI page is
   open to anyone who can reach it. That includes pushing firmware, changing
   configs and reading credentials. By default the ports bind to `127.0.0.1`.
2. **Credentials are returned in plaintext.** API reads of auth profiles, VPN
   profiles and pipelines decrypt stored secrets, and the API returns them.
3. **Per-device HMAC keys are stored in the portal database.** Anyone who
   compromises the database can sign config updates and Wi-Fi changes for
   every device.
4. **Encryption at rest needs a key.** If `CREDENTIAL_ENCRYPTION_KEY` were
   unset, secrets would be stored in plaintext. The shipped compose file
   requires it.

### Firmware

5. **Firmware OTA has no signature check without the ATECC608B.** Config and
   model OTA refuse to run without the secure element, but the firmware OTA
   code over MQTT does not require a signature when no ATECC608B is present
   and an `ota_broker` is configured. In the shipped build profiles the
   download currently fails before that matters (see 14). The HTTP push server
   refuses without the secure element.
6. **Firmware OTA writes before it verifies.** An image with a bad signature
   is rejected before the device boots it, but it has already overwritten the
   inactive OTA slot. The running firmware is not affected.
7. **Signed config and model updates can be replayed.** The HMAC does not cover
   the version number. Anyone who can publish to the broker can resend an old
   signed update with a higher version and have it accepted, or send a very
   high version to block later updates. Models pushed over HTTP carry no
   version at all.
8. **Dev mode uses a fixed all-zero key.** `CONFIG_CRYPTO_STORE_DEV_MODE_FALLBACK`
   (the `devkit` build profile) makes credential encryption trivially
   reversible. Nothing stops it from being combined with secure boot.
9. **Wi-Fi credentials are trusted on first use.** A device that has no stored
   Wi-Fi HMAC or nonce accepts its Wi-Fi credentials without verification.
10. **Signed HTTP requests can be replayed.** HMAC-signed HTTP ingress requests
    are not checked for timestamp freshness or reuse.
11. **No certificate pinning.** Cloud egress relies on the CA bundle or a CA
    PEM you supply.
12. **MQTT credentials can travel in cleartext.** If an `mqtt://` (not
    `mqtts://`) broker is configured with a username and password, they are
    sent in cleartext. Nothing warns you.
13. **No persistent audit log.** Security events go only to the volatile
    serial log.
14. **Firmware OTA over MQTT does not work in the shipped profiles.** No server
    verification is configured, so ESP-IDF refuses to start the download.
15. **Old signed firmware is accepted.** There is no downgrade protection.
16. **Rollback is limited.** New firmware is marked valid at the start of boot,
    so a failure after that point does not roll back.
17. **A signature check can be skipped.** If the update partition lookup fails,
    `ota_firmware.c` logs a warning and continues instead of refusing.

### Development services

18. **The `dev/` stacks are for development only.** Mosquitto allows anonymous
    access, and InfluxDB and Grafana use the credentials from your `.env`.

The portal also uses Next.js 14.2.35, which has known critical vulnerabilities.
See [STATUS.md](STATUS.md).
