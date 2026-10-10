# SOLMU rev A errata

Known problems with the rev A board as built. Each entry gives the problem,
the symptom, the workaround (a bodge or a firmware mitigation) and the planned
fix for a later revision.

<!--
  DRAFT. The entries below are inferred from firmware changes made after
  bring-up. The maintainer must confirm, correct or complete each one before
  release, and add any hardware bodges, ideally with a photo in images/.
-->

## E1: Brownout resets during Wi-Fi transmit

- **Problem:** Wi-Fi TX current spikes pull +3V3 below the ESP32-C6 brownout
  threshold, especially on battery. *(Root cause to be confirmed: LDO
  headroom at low VBAT, bulk capacitance, or battery/connector resistance.)*
- **Symptom:** random resets under radio load. The reset reason is brownout.
- **Workaround:** the firmware does three things:
  - sets the brownout detector to level 3 (~2.55 V) instead of level 7
    (`firmware/sdkconfig.defaults`)
  - reduces Wi-Fi TX power
  - logs brownout diagnostics at boot
- **Planned fix:** *(to be decided, e.g. more bulk capacitance on +3V3, or a
  low-dropout buck-boost instead of the LDO.)*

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

## E3: Silkscreen and title-block text

- **Problem:** the silkscreen says "30x40mm", but the board is 41 × 58.6 mm.
  The revision fields are inconsistent ("PROTOYPE" / "1.0"), and the schematic
  title has a typo.
- **Symptom:** cosmetic only.
- **Workaround:** none needed.
- **Planned fix:** correct them in the next revision.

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
