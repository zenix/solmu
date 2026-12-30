# SOLMU rev A errata

Known problems with the rev A board as built. Each entry gives the problem,
the symptom, the workaround (a bodge or a firmware mitigation) and the planned
fix for a later revision.

<!--
  DRAFT. The entries below are inferred from firmware changes made after
  bring-up. The maintainer must confirm, correct or complete each one before
  release, and add any hardware bodges, ideally with a photo in images/.
-->

## E1: Brownout resets during Wi-Fi transmit (R7 sets the input limit too low)

- **Problem:** R7 (18 kΩ on the BQ25185 ILIM/VSET pin) limits the USB input
  current to 500 mA (475 mA typical). That is too low for this board: Wi-Fi
  transmit peaks and battery charging (300 mA) share it, and +3V3 can dip
  below the ESP32-C6 brownout threshold. The boards were assembled as
  designed; the design value is wrong.
- **Symptom:** random resets under radio load. The reset reason is brownout.
- **Workaround:** replace R7 with **13 kΩ** (0603, 1%), which sets a 1.1 A
  input limit and keeps the 4.2 V battery voltage (BQ25185 datasheet,
  Table 7-1). Use a USB supply that can deliver it. The firmware also reduces
  the problem:
  - sets the brownout detector to level 3 (~2.55 V) instead of level 7
    (`firmware/sdkconfig.defaults`)
  - reduces Wi-Fi TX power
  - logs brownout diagnostics at boot
- **Planned fix:** R7 = 13 kΩ in the next revision. The rev A schematic, PCB
  and BOM still say 18 kΩ.
- **Limits of this fix:** no test result with 13 kΩ is recorded here yet. R7
  has no effect when the board runs on battery alone, so resets there would
  have another cause. The AP2112 regulator is still rated for 600 mA on +3V3.

## E2: USB D+ back-drives VBUS when running on battery

- **Problem:** when the board runs on battery with no USB host, the ESP32-C6
  USB PHY's D+ pull-up leaks about 2.7 V through the protection diodes onto
  the USB lines and VBUS.
- **Symptom:** a few volts appear on VBUS with no cable, the charger status is
  wrong, and current is wasted.
- **Workaround:** the firmware's USB power manager (`firmware/main/main.c`)
  detects that USB is absent from the fuel-gauge charge rate and the USB
  Serial/JTAG state. It then disables the D+ pull-up and puts D+/D− in hi-Z.
  It probes for a host every two minutes and restarts when charging resumes.
- **Planned fix:** *(to be decided, e.g. gate the USB data lines with VBUS
  presence, or add a VBUS-detect GPIO.)*

## E3: PCB title-block text

- **Problem:** the title block in the PCB file says "30x40mm", but the board is
  41 × 58.6 mm. It also mentions a 2-layer prototype, but rev A has 4 layers.
- **Symptom:** cosmetic only. The text is not printed on the board.
- **Workaround:** none needed.
- **Planned fix:** correct it in the next revision. The schematic title block
  is already corrected.

## E4: TP1 / VBUS via not connected on built boards

- **Problem:** on the rev A boards (ordered with the 2026-04-07 Gerbers), a
  VBUS via and test point TP1 are not connected to the VBUS net. KiCad DRC on
  that revision reports 2 unconnected items, 1 dangling via and 2 dangling
  tracks.
- **Symptom:** TP1 does not show VBUS. The boards otherwise power, charge and
  run the firmware normally.
- **Workaround:** measure VBUS elsewhere, for example at the USB-C connector or
  at FB1.
- **Planned fix:** the connection is already added in `esp32c6-iot-sensor.kicad_pcb`
  (2026-04-19). It is not yet fabricated or tested.

<!-- Add further entries (E5, …) for any bodge wires, value changes or DNP parts. -->
