#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# build.sh — Build SOLMU gateway firmware via Docker (macOS + Linux).
# No local ESP-IDF installation required.
#
# Usage:
#   ./build.sh              standard build
#   ./build.sh --clean      full clean + rebuild
#   ./build.sh --devkit     stock ESP32-C6 DevKit, no ATECC608B (INSECURE dev mode)
#   ./build.sh --out-dir DIR  write artifacts to DIR
#
# Requires Docker to be running (./install.sh handles the setup).
# For a native IDF build (advanced), use ./build-native.sh instead.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

args=()
for arg in "$@"; do
    case "$arg" in
        --clean)  args+=(--clean) ;;
        --devkit) args+=(--profile devkit) ;;
        *)       args+=("$arg") ;;
    esac
done

exec "$REPO_ROOT/docker-build.sh" ${args[@]+"${args[@]}"}
