# Security policy

## Reporting a vulnerability

Please **do not open a public issue** for security problems. Report them
privately through GitHub's
[private vulnerability reporting](https://github.com/zenix/solmu/security/advisories/new)
("Report a vulnerability" on the Security tab).

SOLMU is maintained on a best-effort basis by one person in their spare time.
Here is what you can expect:

- I acknowledge reports when I can, usually within two weeks.
- Security reports go ahead of all other work on the project.
- Fixes go into the latest release only. Older releases are not patched.
- I will credit you in the advisory unless you ask me not to.

## Supported versions

| Version | Supported |
|---|---|
| Latest release (0.1.x) | Yes |
| Anything older | No |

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
   model OTA refuse to run without the secure element, but firmware OTA over
   MQTT accepts unsigned images when no ATECC608B is present and an
   `ota_broker` is configured. The HTTP push server refuses without the
   secure element.
6. **Firmware OTA writes before it verifies.** An image with a bad signature
   is rejected before the device boots it, but it has already overwritten the
   inactive OTA slot. The running firmware is not affected.
7. **Model OTA erases before it authenticates.** The model partition is erased
   on the first chunk, before the HMAC check completes. A forged payload can
   repeatedly erase the model, though it cannot replace it.
8. **Dev mode uses a fixed all-zero key.** `CONFIG_CRYPTO_STORE_DEV_MODE_FALLBACK`
   (the `devkit` build profile) makes credential encryption trivially
   reversible. Nothing stops it from being combined with secure boot.
9. **Wi-Fi credentials are trusted on first use.** A device that has no stored
   Wi-Fi HMAC or nonce accepts its Wi-Fi credentials without verification.
10. **Signed HTTP requests can be replayed.** HMAC-signed HTTP ingress requests
    are not checked for timestamp freshness or reuse.
11. **No certificate pinning.** OTA downloads and cloud egress rely on the CA
    bundle or a CA PEM you supply.
12. **MQTT credentials can travel in cleartext.** If an `mqtt://` (not
    `mqtts://`) broker is configured with a username and password, they are
    sent in cleartext. Nothing warns you.
13. **No persistent audit log.** Security events go only to the volatile
    serial log.

### Development services

14. **The `dev/` stacks are for development only.** Mosquitto allows anonymous
    access, and InfluxDB and Grafana use the credentials from your `.env`.

Pull requests that address any of these are very welcome. Please open an issue
first to agree on the approach.
