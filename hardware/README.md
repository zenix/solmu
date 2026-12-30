# SOLMU hardware

A battery-powered ESP32-C6 gateway and sensor board with a hardware secure
element. It was designed in **KiCad 9.0** for JLCPCB fabrication and
Economic (top-side SMD) assembly.

> [!IMPORTANT]
> **Not certified. For development and evaluation only.** The design has no
> CE, FCC, UKCA or any other certification. If you build boards from it and
> sell or deploy them, you are responsible for compliance, including radio,
> EMC, safety and battery transport rules. The ESP32-C6-WROOM-1U module has
> its own radio certification, but that does not certify the finished board.
> It is provided "as is" under CERN-OHL-P-2.0, with no warranty.

## Revisions

| Revision | Status | Directory |
|---|---|---|
| Rev A | **Built and running the SOLMU firmware**, with known errata | [`rev-a/`](rev-a/), [ERRATA](rev-a/ERRATA.md) |

## Board summary (rev A)

| | |
|---|---|
| MCU | ESP32-C6-WROOM-1U-N8 (Wi-Fi 6, BLE 5, 802.15.4; U.FL antenna) |
| Secure element | ATECC608B-MAHDA-S on I2C (GPIO 6/7, address 0x60) |
| Battery charger | TI BQ25185DLHR with power path: 300 mA charge, 500 mA input limit (too low, see erratum [E1](rev-a/ERRATA.md)), 4.2 V |
| Fuel gauge | MAX17048G+T10, 1-cell Li-ion/LiPo, I2C, alert on GPIO4 |
| Regulator | AP2112R5-3.3 LDO, 600 mA, always on from VSYS |
| USB | USB-C 2.0 Full Speed to the native USB Serial/JTAG, with USBLC6-2 ESD protection |
| Battery | JST-PH 2-pin (J1) |
| Expansion | Qwiic / STEMMA QT (J2), 1x4 header (J4) |
| PCB | 4 layers (F.Cu signal, In1 GND, In2 GND + power, B.Cu signal/GND), 41 × 58.6 mm |
| Parts | 25 unique and 45 assembled (excluding mounting holes and test points), all with LCSC part numbers |

The power tree:

```
USB-C (J3) ─► FB1 ─► VBUS ─► BQ25185 ─┬─ SYS ─► VSYS ─► AP2112 ─► +3V3
                                      └─ BAT ─► VBAT ─► MAX17048, J1 (battery)
```

## Files in `rev-a/`

| File | What it is |
|---|---|
| `esp32c6-iot-sensor.kicad_pro`, `.kicad_sch`, `.kicad_pcb` | KiCad 9 project, schematic and PCB |
| `fp-lib-table`, `sym-lib-table`, `esp32c6_iot_custom.kicad_sym` | Library tables and the project symbol library |
| `gerbers/` | Gerber and drill files, plus `gerbers.zip`: the exact set the rev A boards were ordered from on 2026-04-07 |
| `jlcpcb_bom.csv`, `jlcpcb_cpl.csv` | JLCPCB assembly BOM (with LCSC part numbers) and placement file |
| `jlcpcb_rotations.json` | KiCad-to-JLCPCB rotation offsets (see below) |
| `esp32c6-iot-sensor.step` | 3D model of the assembled board |
| `schematic.pdf` | Schematic, exported with `kicad-cli` |

The KiCad files are published as they were used to design the board, except
that text errors in the schematic and PCB title blocks were corrected on
2026-12-30, including an incorrect "EU CE/RED" note. The circuit and the board
layout are unchanged.

### Gerbers vs. PCB file

The Gerbers in `gerbers/` are **as built**. The rev A boards were ordered from
JLCPCB with exactly these files on 2026-04-07.

The `.kicad_pcb` has one later change that has **not been fabricated or
tested**. It was made 2026-04-17 to 04-19 and adds a short VBUS segment on
In2.Cu, which connects a VBUS via and test point TP1 that are unconnected on
the built boards (erratum [E4](rev-a/ERRATA.md#e4-tp1--vbus-via-not-connected-on-built-boards)).

- To reproduce a rev A board exactly, order from `gerbers/`.
- To include the fix, regenerate the Gerbers from the PCB file. Treat the
  result as untested.

### DRC notes

`kicad-cli pcb drc` reports the following on the current PCB. All are
reviewed and accepted:

- **Solder-mask bridges:** 5, on the MAX17048 (U7) 0.5 mm-pitch DFN. This is
  normal for this package at JLCPCB.
- **Silkscreen warnings:** silkscreen clipped by the board edge or the solder
  mask, or overlapping. Cosmetic only.
- **"Unconnected" pin-2 pads on SW1 (RESET) and SW2 (BOOT):** the PTS810
  footprint has 4 pads for 2 terminals, and pads with the same number connect
  inside the switch.
- **Missing footprint/symbol library warnings:** see
  [External part libraries](#external-part-libraries).

### External part libraries

The project uses the stock KiCad 9 libraries plus four parts whose symbols
and footprints came from third-party sources. The library files themselves
are **not redistributed here**.

Copies of these parts are **embedded in the schematic and PCB**, so the
project opens and produces fabrication output without them. ERC and DRC will
warn that their libraries are missing.
You only need the original libraries to **edit or re-link** these parts, for
example with "Update symbols/footprints from library":

| Part | Library name in the design | Source | License of the part model |
|---|---|---|---|
| TI BQ25185DLHR | `BQ25185DLHR` | [SnapEDA / SnapMagic Search](https://www.snapeda.com/parts/BQ25185DLHR/Texas+Instruments/view-part/) | [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/) with Design Exception 1.0 |
| Analog Devices MAX17048G+T10 | `MAX17048G_T10` | [SnapEDA / SnapMagic Search](https://www.snapeda.com/parts/MAX17048G+T10/Analog+Devices/view-part/) | CC BY-SA 4.0 with Design Exception 1.0 |
| Diodes Inc. AP2112R5-3.3TRG1 | `2026-03-16_18-44-58` (imported) | [Ultra Librarian](https://www.ultralibrarian.com/legal) (believed, from the naming) | Proprietary, Ultra Librarian terms |
| Espressif ESP32-C6-WROOM-1U-N8 | `ESP32-C6-WROOM-1U-N8` | [Ultra Librarian](https://www.ultralibrarian.com/legal) (believed, from the naming) | Proprietary, Ultra Librarian terms |

These embedded models remain under their providers' terms and are not
relicensed under CERN-OHL-P-2.0. The SnapEDA design exception allows its
models to be used in a design without putting the design under CC BY-SA.

The AP2112 and ESP32-C6 module symbols and footprints belong to their
respective owners. They are included only as part of this board design, and
this repository gives no permission to extract or reuse them. Ultra Librarian's
terms do not clearly allow publishing them in an open design. Get your own copy
from the original source, or replace them with equivalents, for example from
the KiCad or
[Espressif](https://github.com/espressif/kicad-libraries) libraries. If you own
rights in these models and object to their inclusion, please open an issue.

### Datasheets

Datasheets are not included, because they are the manufacturers' copyright.
Get them from the manufacturers:
[ESP32-C6-WROOM-1](https://www.espressif.com/sites/default/files/documentation/esp32-c6-wroom-1_wroom-1u_datasheet_en.pdf),
[ESP32 hardware design guidelines](https://docs.espressif.com/projects/esp-hardware-design-guidelines/en/latest/esp32c6/),
[ATECC608B](https://www.microchip.com/en-us/product/atecc608b),
[BQ25185](https://www.ti.com/product/BQ25185),
[MAX17048](https://www.analog.com/en/products/max17048.html),
[AP2112](https://www.diodes.com/part/view/AP2112),
[USBLC6-2](https://www.st.com/en/protections-and-emi-filters/usblc6-2.html).

## Ordering from JLCPCB

1. Upload `rev-a/gerbers/gerbers.zip` (as built). Choose 4 layers, the
   JLCPCB standard stackup, 1.6 mm.
2. Enable SMT assembly on the top side (Economic), and upload
   `jlcpcb_bom.csv` and `jlcpcb_cpl.csv`.
3. **Check every part in JLCPCB's placement preview.** The CPL Y axis is
   inverted relative to KiCad (`y = -y_kicad`).
   - Rotation is `(kicad_rotation + jlcpcb_offset) % 360`, with the offsets
     stored in `jlcpcb_rotations.json`.
   - J1, J3 and J4 also carry manual position offsets
     (J1 x −0.95 mm, J3 y −1.5 mm, J4 y −3.9 mm).
   - JLCPCB's footprint library changes over time, so verify these again
     before you order.
4. The mounting holes (H1–H4) and test points (TP1–TP5) are not assembled.

## Revision names

The schematic, the PCB file and the board's silkscreen say "PROTOTYPE". The
Gerber job file says revision "1.0". Both mean rev A.

## Using it with the firmware

Build the firmware with the default profile (`firmware/build.sh`). The pin
assignments in `firmware/sdkconfig.defaults` match this board. Provision the
ATECC608B before deploying, as described in
[ATECC608B_PROVISIONING.md](../firmware/docs/ATECC608B_PROVISIONING.md).
Provisioning is irreversible, so practise on a spare chip.

## License

The design files are licensed under [CERN-OHL-P-2.0](../LICENSES/CERN-OHL-P-2.0.txt)
(permissive), except for the embedded third-party part models listed above.
The SOLMU name and the "J Timonen" silkscreen credit are not trademarks, but
please don't present modified boards as the original SOLMU design.
