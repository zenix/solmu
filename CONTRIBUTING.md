# Contributing to SOLMU

> **The project is parked, but pull requests are welcome**, especially for the
> known problems in [STATUS.md](STATUS.md). The maintainer plans no further work
> of their own, so reviews may be slow.

Thanks for your interest. SOLMU is a reference design maintained in spare time
(about an hour a week), so some ground rules keep it manageable.

## Before you start

| What | Where |
|---|---|
| Questions, ideas, "how do I…" | [GitHub Discussions](https://github.com/zenix/solmu/discussions) |
| Bugs | An [issue](https://github.com/zenix/solmu/issues/new/choose), using the bug template |
| New plugin (ingress, filter, transform or egress) | Welcome as a pull request with tests |
| Changes to the core (router, OTA, crypto, portal data model) | **Open an issue first** so we can agree on the approach before you write code |
| Security problems | **Never** in public. See [SECURITY.md](SECURITY.md) |

Please don't ask for support over email or DMs. Discussions keep answers
findable for the next person.

## Developer Certificate of Origin (DCO)

Every commit must be signed off. Signing off certifies that you wrote the
change, or otherwise have the right to submit it under the project's license,
as set out in the [DCO](https://developercertificate.org/). Add the sign-off
with `-s`:

```bash
git commit -s -m "Add foo_bar egress"
```

This appends `Signed-off-by: Your Name <you@example.com>`. Contributions are
accepted under the license of the directory they touch: Apache-2.0 for code,
CERN-OHL-P-2.0 for `hardware/`, and CC-BY-4.0 for docs. There is no CLA.

## Licensing headers

New source files need an SPDX header. The easiest way to add one is the
[REUSE tool](https://reuse.software):

```bash
reuse annotate --copyright "Your Name" --year 2026 --license Apache-2.0 path/to/file.c
reuse lint
```

CI runs `reuse lint` and rejects files without license information.

## Building and testing

### Firmware

```bash
cd firmware
./build.sh            # SOLMU board / ATECC608B build (Docker, ESP-IDF v5.5.3)
./build.sh --devkit   # stock DevKit, insecure dev mode
```

The unit tests (`tests/unit`) and system tests (`tests/system`, `run_system_tests.sh`)
run **on real hardware**. See [firmware/docs/TESTING.md](firmware/docs/TESTING.md).
CI only builds the firmware. If your change touches runtime behaviour, say in
the PR which tests you ran on which board.

### Portal

```bash
cd portal
cp .env.example .env   # set POSTGRES_PASSWORD and CREDENTIAL_ENCRYPTION_KEY
docker compose up --build
```

The frontend must pass `npx tsc --noEmit` and `npx next build`. The Playwright
e2e suite lives in `portal/e2e`. Its `smoke` tier needs no device and runs in
CI. The other tiers need a gateway on the network. See
[portal/e2e/README.md](portal/e2e/README.md).

## Writing a plugin

A module is one C file that registers itself with `REGISTER_MODULE()`. See
[firmware/README.md, "Writing a new module"](firmware/README.md#writing-a-new-module-plugin)
for a worked example. A plugin PR should include:

- The module source file, plus its `CMakeLists.txt` entry.
- Unit tests under the component's `test/` directory.
- A section in [firmware/CONFIGURATION.md](firmware/CONFIGURATION.md)
  documenting its config keys.
- If the portal should author it: a form under
  `portal/frontend/components/forms/` and a validator rule in
  `portal/backend/validators/`.

## Pull requests

- Keep each PR to one concern. Small PRs get reviewed faster.
- Describe what changed and why, and how you tested it.
- Reviews may take a while.
