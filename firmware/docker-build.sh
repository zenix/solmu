#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# Build SOLMU gateway firmware in a Docker container.
# Usage: ./docker-build.sh [OPTIONS]
#   --out-dir DIR       Write build artifacts to DIR (host path) instead of ./build
#   --image TAG         Use image TAG (default: espressif/idf:v5.5.3)
#   --project-dir DIR   Build a subproject at DIR relative to repo root
#                       (e.g. system_test, tests/unit)
#   --clean             Full clean (remove build/ and sdkconfig) before building
#   --profile NAME      Overlay sdkconfig.defaults.NAME (e.g. devkit). Builds into
#                       build-NAME/ with its own sdkconfig so profiles don't mix.
#
# Examples:
#   ./docker-build.sh
#   ./docker-build.sh --clean
#   ./docker-build.sh --project-dir system_test
#   ./docker-build.sh --out-dir ./out --image espressif/idf:v5.3

set -e

IDF_TARGET="${IDF_TARGET:-esp32c6}"
IMAGE="${IMAGE:-espressif/idf:v5.5.3}"
OUT_DIR=""
PROJECT_SUBDIR=""
CLEAN_BUILD=""
PROFILE=""

while [[ $# -gt 0 ]]; do
    case "$1" in
        --out-dir)
            OUT_DIR="$2"
            shift 2
            ;;
        --image)
            IMAGE="$2"
            shift 2
            ;;
        --project-dir)
            PROJECT_SUBDIR="$2"
            shift 2
            ;;
        --clean)
            CLEAN_BUILD=1
            shift
            ;;
        --profile)
            PROFILE="$2"
            shift 2
            ;;
        *)
            echo "Unknown option: $1" >&2
            echo "Usage: $0 [--out-dir DIR] [--image TAG] [--project-dir DIR] [--profile NAME] [--clean]" >&2
            exit 1
            ;;
    esac
done

REPO_ROOT="$(cd "$(dirname "$0")" && pwd)"
cd "$REPO_ROOT"

UID_FLAG=""
if [[ "$(uname)" = Linux ]]; then
    UID_FLAG="-u $(id -u)"
fi

# Avoid git "dubious ownership" when repo is mounted from host
export IDF_GIT_SAFE_DIR="${IDF_GIT_SAFE_DIR:-/project}"

# Work dir inside the container
WORKDIR="/project"
[ -n "$PROJECT_SUBDIR" ] && WORKDIR="/project/$PROJECT_SUBDIR"

# Build command: optionally clean first
if [[ -n "$PROFILE" ]]; then
    IDF_ARGS="-B build-$PROFILE -D SDKCONFIG=build-$PROFILE/sdkconfig"
    BUILD_CMD="idf.py $IDF_ARGS set-target $IDF_TARGET && idf.py $IDF_ARGS build"
    [ -n "$CLEAN_BUILD" ] && BUILD_CMD="rm -rf build-$PROFILE && $BUILD_CMD"
else
    BUILD_CMD="idf.py set-target $IDF_TARGET && idf.py build"
    [ -n "$CLEAN_BUILD" ] && BUILD_CMD="rm -rf build sdkconfig && $BUILD_CMD"
fi

if [[ -n "$OUT_DIR" ]]; then
    if [[ -d "$OUT_DIR" ]]; then
        OUT_DIR="$(cd "$OUT_DIR" && pwd)"
    else
        mkdir -p "$OUT_DIR"
        OUT_DIR="$(cd "$OUT_DIR" && pwd)"
    fi
    docker run --rm \
        -v "$REPO_ROOT:/project" \
        -v "$OUT_DIR:/build" \
        -w "$WORKDIR" \
        $UID_FLAG \
        -e HOME=/tmp \
        -e IDF_GIT_SAFE_DIR \
        -e SOLMU_PROFILE="$PROFILE" \
        -e IDF_CCACHE_ENABLE=1 \
        -e NINJAFLAGS="${NINJAFLAGS:--j4}" \
        "$IMAGE" \
        /bin/bash -c "$BUILD_CMD"
    echo "Artifacts written to $OUT_DIR"
else
    docker run --rm \
        -v "$REPO_ROOT:/project" \
        -w "$WORKDIR" \
        $UID_FLAG \
        -e HOME=/tmp \
        -e IDF_GIT_SAFE_DIR \
        -e SOLMU_PROFILE="$PROFILE" \
        -e IDF_CCACHE_ENABLE=1 \
        -e NINJAFLAGS="${NINJAFLAGS:--j4}" \
        "$IMAGE" \
        /bin/bash -c "$BUILD_CMD"
    local_out="$REPO_ROOT${PROJECT_SUBDIR:+/$PROJECT_SUBDIR}/build${PROFILE:+-$PROFILE}"
    echo "Artifacts written to $local_out"
fi
