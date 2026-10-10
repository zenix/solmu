#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# init_device.sh — Scaffold a per-device credential directory.
#
# Usage:
#   ./tests/system/scripts/init_device.sh <shortname>
#   ./tests/system/scripts/init_device.sh default   # migrate legacy flat dotfiles
#
# When called with shortname "default" and legacy flat dotfiles exist directly
# under tests/system/, they are moved into tests/system/devices/default/
# automatically (one-time, idempotent migration).

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SYSTEST_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"

SHORTNAME="${1:-}"
if [ -z "$SHORTNAME" ]; then
    echo "Usage: $0 <shortname>" >&2
    exit 1
fi

DEVICE_DIR="${SYSTEST_DIR}/devices/${SHORTNAME}"

# Create the directory
mkdir -p "$DEVICE_DIR"
echo "Device directory: $DEVICE_DIR"

# ---------------------------------------------------------------------------
# One-time migration: move legacy flat dotfiles into devices/default/
# ---------------------------------------------------------------------------
if [ "$SHORTNAME" = "default" ]; then
    declare -a LEGACY_FILES=(
        .atecc_device_key
        .atecc_slot0_pubkey
        .ecdsa_pubkey
        .psk_key
        .config_hmac_key
        .wifi_prov_key
        .wifi_credentials
        .ota_sign_privkey
        .azure_slot1_key
    )
    migrated=0
    for f in "${LEGACY_FILES[@]}"; do
        src="${SYSTEST_DIR}/${f}"
        dst="${DEVICE_DIR}/${f}"
        if [ -f "$src" ] && [ ! -f "$dst" ]; then
            mv "$src" "$dst"
            echo "  Migrated: $f → devices/default/"
            migrated=$((migrated + 1))
        fi
    done
    if [ "$migrated" -gt 0 ]; then
        echo "  Migration complete: $migrated file(s) moved to devices/default/."
    fi
fi

# ---------------------------------------------------------------------------
# Report which credential files are present and which are missing
# ---------------------------------------------------------------------------
echo ""
echo "Credential checklist for device '${SHORTNAME}':"

declare -A CRED_HINTS=(
    [.atecc_device_key]="PEM EC private key from provisioning (slot 0/8)"
    [.atecc_slot0_pubkey]="Two lines X=<64hex> Y=<64hex> from step4/step6"
    [.ecdsa_pubkey]="Raw 64-byte hex (X||Y) of ATECC slot 0 public key"
    [.psk_key]="openssl rand -hex 32 > .psk_key"
    [.config_hmac_key]="openssl rand -hex 32 > .config_hmac_key"
    [.wifi_prov_key]="openssl rand -hex 32 > .wifi_prov_key"
    [.wifi_credentials]="printf 'WIFI_SSID=...\nWIFI_PASS=...\n' > .wifi_credentials"
    [.ota_sign_privkey]="Run scripts/provision_atecc608b/generate_ota_key.sh (then flash step8 to Slot 10)"
    [.azure_slot1_key]="Azure SAS key hex  (optional)"
)

for f in \
    .atecc_device_key .atecc_slot0_pubkey .ecdsa_pubkey \
    .psk_key .config_hmac_key .wifi_prov_key .wifi_credentials \
    .ota_sign_privkey .azure_slot1_key; do
    if [ -f "${DEVICE_DIR}/${f}" ]; then
        echo "  [OK]     $f"
    else
        echo "  [MISSING] $f — ${CRED_HINTS[$f]:-}"
    fi
done

echo ""
echo "Run tests with: ./run_system_tests.sh --flash --device ${SHORTNAME} [PORT]"
