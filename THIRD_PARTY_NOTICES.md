# Third-party notices

SOLMU depends on, and its firmware binaries contain, the third-party software
listed below. **Ship this file with every firmware binary you distribute**,
because the binaries include Microchip CryptoAuthLib, whose terms require it.

## Firmware (linked into the binary)

| Component | Version | License | How it is included |
|---|---|---|---|
| [ESP-IDF](https://github.com/espressif/esp-idf) and its bundled components (FreeRTOS, lwIP, mbedTLS, NimBLE, cJSON, esp-mqtt, …) | v5.5.3 | Apache-2.0 (components: Apache-2.0, MIT, BSD) | Build toolchain and SDK. See ESP-IDF's `COPYRIGHT.rst` for the per-component list |
| [espressif/esp-cryptoauthlib](https://components.espressif.com/components/espressif/esp-cryptoauthlib) (Microchip CryptoAuthLib) | 3.7.9~1 | Microchip license, see below. **Not OSI-approved** | Downloaded from the ESP Component Registry at build time. Never vendored |
| [espressif/esp-tflite-micro](https://components.espressif.com/components/espressif/esp-tflite-micro) | 1.3.5 | Apache-2.0 | ESP Component Registry |
| [espressif/esp-nn](https://components.espressif.com/components/espressif/esp-nn) | 1.1.2 | Apache-2.0 | ESP Component Registry |
| [esp_wireguard](https://github.com/trombik/esp_wireguard) (WireGuard for ESP-IDF) | 0.9.0 | BSD-3-Clause. Crypto reference code: MIT and public domain | Vendored in `firmware/components/esp_wireguard`. Its own `LICENSE` file is kept |
| [yxml](https://dev.yorhel.nl/yxml) | 2014 | MIT | Vendored in `firmware/components/gateway_ingress/yxml` |

### Microchip CryptoAuthLib terms

CryptoAuthLib may be used **only with Microchip products**. In SOLMU it talks
to the ATECC608B secure element. Its terms and disclaimer, reproduced as they
require:

```
(c) 2015-2023 Microchip Technology Inc. and its subsidiaries.

Subject to your compliance with these terms, you may use the Microchip Software
and any derivatives exclusively with Microchip products. It is your
responsibility to comply with third party license terms applicable to your
use of third party software (including open source software) that may
accompany Microchip Software.

Redistribution of this Microchip Software in source or binary form is allowed
and must include the above terms of use and the following disclaimer with the
distribution and accompanying materials.

THIS SOFTWARE IS SUPPLIED BY MICROCHIP "AS IS". NO WARRANTIES, WHETHER
EXPRESS, IMPLIED OR STATUTORY, APPLY TO THIS SOFTWARE, INCLUDING ANY IMPLIED
WARRANTIES OF NON-INFRINGEMENT, MERCHANTABILITY, AND FITNESS FOR A
PARTICULAR PURPOSE. IN NO EVENT WILL MICROCHIP BE LIABLE FOR ANY INDIRECT,
SPECIAL, PUNITIVE, INCIDENTAL OR CONSEQUENTIAL LOSS, DAMAGE, COST OR EXPENSE
OF ANY KIND WHATSOEVER RELATED TO THE SOFTWARE, HOWEVER CAUSED, EVEN IF
MICROCHIP HAS BEEN ADVISED OF THE POSSIBILITY OR THE DAMAGES ARE FORESEEABLE.
TO THE FULLEST EXTENT ALLOWED BY LAW, MICROCHIP'S TOTAL LIABILITY ON ALL
CLAIMS IN ANY WAY RELATED TO THIS SOFTWARE WILL NOT EXCEED THE AMOUNT OF
FEES, IF ANY, THAT YOU HAVE PAID DIRECTLY TO MICROCHIP FOR THIS SOFTWARE.
```

## Portal (control UI)

The portal's dependencies are installed from PyPI and npm at build time. None
of them are vendored. All of them use permissive licenses: MIT, BSD-2/3-Clause,
ISC, Apache-2.0 or 0BSD.

The exceptions to that list:

- **paho-mqtt:** dual EPL-2.0 OR BSD-3-Clause; SOLMU uses it under BSD-3-Clause.
- **certifi:** MPL-2.0. Used unmodified.
- **caniuse-lite:** a data package under CC-BY-4.0.

The licenses were scanned for v0.1.0 as follows:

- Backend: [`pip-licenses`](https://pypi.org/project/pip-licenses/).
- Frontend: [`license-checker`](https://www.npmjs.com/package/license-checker).

The frontend scan found 190 MIT, 9 ISC, 7 Apache-2.0, 1 BSD-3-Clause, 1 0BSD
and 1 CC-BY-4.0 packages.

Direct backend dependencies:
- FastAPI (MIT), Uvicorn (BSD-3-Clause), Pydantic (MIT)
- SQLAlchemy (MIT), Alembic (MIT), asyncpg (Apache-2.0)
- paho-mqtt (EPL-2.0 OR BSD-3-Clause), pyserial (BSD-3-Clause)
- python-multipart (Apache-2.0), websockets (BSD-3-Clause)
- cryptography (Apache-2.0 OR BSD-3-Clause), httpx (BSD-3-Clause)

Direct frontend dependencies:
- Next.js (MIT), React (MIT)
- Tailwind CSS (MIT), Radix UI (MIT)
- react-hook-form (MIT), zod (MIT), dnd-kit (MIT)
- shiki (MIT), lucide-react (ISC)
- clsx (MIT), tailwind-merge (MIT), class-variance-authority (Apache-2.0)

## Development services (Docker images, not redistributed)

These are pulled as container images. They are not part of this repository:

- Eclipse Mosquitto (EPL-2.0 / EDL-1.0)
- PostgreSQL (PostgreSQL License)
- InfluxDB (MIT)
- Grafana (AGPL-3.0, run unmodified as a separate service)
- Node.js and Python base images

## Hardware

The KiCad design is licensed under CERN-OHL-P-2.0. It embeds symbols and
footprints for these four parts, which came from third-party libraries:

- BQ25185DLHR and MAX17048G+T10: from SnapEDA (SnapMagic Search), CC BY-SA 4.0
  with Design Exception 1.0
- AP2112R5-3.3 and ESP32-C6-WROOM-1U-N8: believed to be from Ultra Librarian;
  proprietary, not covered by this repository's licenses

Those models remain under their providers' terms. See `hardware/README.md`.
