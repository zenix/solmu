#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# install.sh — Bootstrap dev dependencies for iot-gw-esp32 on macOS (Intel/ARM)
# and Ubuntu/Debian.
#
# Usage:
#   ./install.sh          install Docker, Python tools, serial helpers
#   ./install.sh -d       also add user to dialout group (Linux serial access)
#   ./install.sh --help
#
# After install, the primary workflows are:
#   ./build.sh                      — build firmware in Docker (no local IDF needed)
#   ./run_firmware.sh --flash       — build + flash via host esptool
#   ./run_system_tests.sh --flash   — run system tests (Docker broker + host flash)

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

log()  { echo "[install] $*"; }
warn() { echo "[install] WARN: $*" >&2; }
die()  { echo "[install] ERROR: $*" >&2; exit 1; }

# ---------------------------------------------------------------------------
# OS detection
# ---------------------------------------------------------------------------
detect_os() {
    OS="$(uname -s)"
    case "$OS" in
        Darwin)
            ARCH="$(uname -m)"
            log "Detected: macOS ($ARCH)"
            ;;
        Linux)
            if [ -f /etc/os-release ]; then
                # shellcheck source=/dev/null
                . /etc/os-release
                OS_ID="${ID:-linux}"
                OS_VERSION="${VERSION_ID:-}"
                log "Detected: $PRETTY_NAME"
            else
                OS_ID="linux"
                warn "Cannot read /etc/os-release; assuming generic Linux."
            fi
            ;;
        *)
            die "Unsupported OS: $OS. Only macOS and Linux are supported."
            ;;
    esac
}

# ---------------------------------------------------------------------------
# macOS install helpers
# ---------------------------------------------------------------------------

ensure_homebrew() {
    if command -v brew &>/dev/null; then
        log "Homebrew already installed: $(brew --version | head -1)"
        return 0
    fi
    log "Installing Homebrew..."
    /bin/bash -c "$(curl -fsSL https://raw.githubusercontent.com/Homebrew/install/HEAD/install.sh)"
    # Add brew to PATH for Apple Silicon
    if [ -f /opt/homebrew/bin/brew ]; then
        eval "$(/opt/homebrew/bin/brew shellenv)"
    fi
}

install_macos() {
    ensure_homebrew

    local pkgs_needed=()
    for pkg in cmake ninja ccache openssl socat; do
        if ! brew list --formula "$pkg" &>/dev/null 2>&1; then
            pkgs_needed+=("$pkg")
        fi
    done

    # GNU coreutils provides realpath and timeout on macOS
    if ! brew list --formula coreutils &>/dev/null 2>&1; then
        pkgs_needed+=(coreutils)
    fi

    if [ ${#pkgs_needed[@]} -gt 0 ]; then
        log "Installing Homebrew packages: ${pkgs_needed[*]}"
        brew install "${pkgs_needed[@]}"
    else
        log "Homebrew packages already installed."
    fi

    # Add GNU coreutils to PATH (provides realpath, timeout without 'g' prefix)
    local coreutils_path
    coreutils_path="$(brew --prefix)/opt/coreutils/libexec/gnubin"
    if [ -d "$coreutils_path" ] && [[ ":$PATH:" != *":$coreutils_path:"* ]]; then
        log "Adding GNU coreutils to PATH for this session."
        log "  Add to your shell profile: export PATH=\"$coreutils_path:\$PATH\""
        export PATH="$coreutils_path:$PATH"
    fi

    install_docker_macos
    install_python_tools
}

install_docker_macos() {
    if command -v docker &>/dev/null && docker info &>/dev/null 2>&1; then
        log "Docker already running: $(docker --version)"
        return 0
    fi
    if command -v docker &>/dev/null; then
        warn "Docker installed but daemon not running. Start Docker Desktop and re-run."
        return 0
    fi
    log "Docker Desktop not found."
    log "Install it from: https://www.docker.com/products/docker-desktop/"
    log "Or via Homebrew: brew install --cask docker"
    log ""
    log "Re-run this script after Docker Desktop is installed and running."
    exit 1
}

# ---------------------------------------------------------------------------
# Linux install helpers
# ---------------------------------------------------------------------------

install_linux() {
    if [ "$(id -u)" -ne 0 ] && ! sudo -n true 2>/dev/null; then
        die "This script needs sudo to install packages."
    fi

    log "Updating package lists..."
    sudo apt-get update -qq

    log "Installing system packages..."
    sudo apt-get install -y -q --no-install-recommends \
        curl \
        ca-certificates \
        gnupg \
        lsb-release \
        python3 \
        python3-pip \
        python3-venv \
        mosquitto-clients \
        socat \
        netcat-openbsd \
        openssl \
        xxd \
        lsof \
        ccache

    install_docker_linux
    install_python_tools

    # Docker group
    if ! groups "$USER" 2>/dev/null | grep -q '\bdocker\b'; then
        log "Adding $USER to group 'docker'..."
        sudo usermod -aG docker "$USER"
        log "Log out and back in (or run: newgrp docker) for this to take effect."
    else
        log "User $USER already in group 'docker'."
    fi
}

install_docker_linux() {
    if command -v docker &>/dev/null && docker --version 2>/dev/null | grep -qE " 2[4-9]\.|[3-9][0-9]\."; then
        log "Docker 24+ already installed: $(docker --version)"
        if ! docker compose version &>/dev/null 2>&1; then
            log "Installing Docker Compose plugin..."
            sudo apt-get install -y -q docker-compose-plugin
        fi
        return 0
    fi

    log "Installing Docker from official repository..."
    local codename
    codename="$(lsb_release -cs 2>/dev/null || . /etc/os-release && echo "$VERSION_CODENAME")"
    local os_id
    os_id="$(. /etc/os-release && echo "$ID")"

    sudo install -d -m 0755 /etc/apt/keyrings
    curl -fsSL "https://download.docker.com/linux/$os_id/gpg" \
        | sudo gpg --dearmor -o /etc/apt/keyrings/docker.gpg
    sudo chmod a+r /etc/apt/keyrings/docker.gpg
    echo "deb [arch=$(dpkg --print-architecture) signed-by=/etc/apt/keyrings/docker.gpg] \
https://download.docker.com/linux/$os_id $codename stable" \
        | sudo tee /etc/apt/sources.list.d/docker.list > /dev/null
    sudo apt-get update -qq
    sudo apt-get install -y -q --no-install-recommends \
        docker-ce docker-ce-cli containerd.io \
        docker-buildx-plugin docker-compose-plugin

    log "Docker installed: $(docker --version)"
}

add_dialout_linux() {
    if groups "$USER" 2>/dev/null | grep -q '\bdialout\b'; then
        log "User $USER already in group 'dialout'."
        return 0
    fi
    log "Adding $USER to group 'dialout' (required for /dev/ttyACM* and /dev/ttyUSB* access)..."
    sudo usermod -aG dialout "$USER"
    log "Log out and back in for dialout group to take effect."
}

# ---------------------------------------------------------------------------
# Python tools (same on both OSes)
# ---------------------------------------------------------------------------

install_python_tools() {
    local pip_cmd="pip3"
    if ! command -v pip3 &>/dev/null; then
        if command -v python3 &>/dev/null; then
            pip_cmd="python3 -m pip"
        else
            die "python3 not found. Install Python 3.9+ first."
        fi
    fi

    log "Installing Python tools..."
    # esptool: flashes firmware and writes NVS partitions (esptool.py)
    # pyserial: serial port access and monitoring
    # paho-mqtt: used by load test Python scripts
    # requests: used by test helpers
    # esp-idf-nvs-partition-gen: standalone nvs_partition_gen.py (no IDF required)
    $pip_cmd install --quiet --upgrade \
        esptool \
        pyserial \
        "paho-mqtt>=2.0" \
        requests \
        esp-idf-nvs-partition-gen \
        2>/dev/null || \
    $pip_cmd install --quiet --upgrade --break-system-packages \
        esptool \
        pyserial \
        "paho-mqtt>=2.0" \
        requests \
        esp-idf-nvs-partition-gen

    log "Python tools installed."

    # Verify esptool.py is on PATH
    if ! command -v esptool.py &>/dev/null && ! python3 -m esptool version &>/dev/null 2>&1; then
        warn "esptool.py not found on PATH. You may need to add $(python3 -m site --user-base)/bin to PATH."
    fi

    # esp_rfc2217_server.py ships with esptool and is used by
    # run_system_tests_docker.sh on macOS to expose the serial port over TCP
    # so the runner container can access it via rfc2217://host.docker.internal.
    if ! command -v esp_rfc2217_server.py &>/dev/null; then
        warn "esp_rfc2217_server.py not on PATH (needed for Docker serial proxy on macOS)."
        warn "  Add $(python3 -m site --user-base)/bin to PATH."
    fi
}

# ---------------------------------------------------------------------------
# sdkconfig.defaults.local bootstrap
# ---------------------------------------------------------------------------

setup_local_config() {
    if [ -f "sdkconfig.defaults.local" ]; then
        log "sdkconfig.defaults.local already exists."
        return 0
    fi
    if [ -f "sdkconfig.defaults.local.template" ]; then
        cp "sdkconfig.defaults.local.template" "sdkconfig.defaults.local"
        log "Created sdkconfig.defaults.local from template."
        log "  Edit it to set your Wi-Fi SSID/password and broker URI."
    fi
}

# ---------------------------------------------------------------------------
# Final verification
# ---------------------------------------------------------------------------

verify_install() {
    echo ""
    log "Verification:"
    local ok=1

    check() {
        local label="$1"; shift
        if "$@" &>/dev/null 2>&1; then
            log "  ✓ $label"
        else
            warn "  ✗ $label — not found or not working"
            ok=0
        fi
    }

    check "docker"            docker info
    check "docker compose"    docker compose version
    check "python3"           python3 --version
    check "esptool.py"        bash -c "esptool.py version || python3 -m esptool version"
    check "pyserial"          python3 -c "import serial"
    check "paho-mqtt"         python3 -c "import paho.mqtt"
    check "nvs_partition_gen" bash -c "nvs_partition_gen.py --help 2>/dev/null || python3 -m esp_idf_nvs_partition_gen --help"
    check "esp_rfc2217_server" bash -c "esp_rfc2217_server.py --help 2>/dev/null || true"

    if [ "$ok" -eq 0 ]; then
        warn "Some tools are missing — check the warnings above."
    else
        log "All required tools present."
    fi
}

# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------

main() {
    local do_dialout=""
    while [ $# -gt 0 ]; do
        case "$1" in
            -d|--dialout) do_dialout=1 ;;
            -h|--help)
                sed -n '2,/^$/s/^# \{0,2\}//p' "$0"
                exit 0
                ;;
            *) die "Unknown option: $1" ;;
        esac
        shift
    done

    log "iot-gw-esp32 dependency installer"
    detect_os

    case "$OS" in
        Darwin) install_macos ;;
        Linux)
            install_linux
            [ -n "$do_dialout" ] && add_dialout_linux
            ;;
    esac

    setup_local_config
    verify_install

    echo ""
    log "Installation complete."
    echo ""
    echo "Quick start:"
    echo "  ./build.sh                             # build firmware in Docker"
    echo "  ./run_firmware.sh --flash              # build + flash to connected ESP32"
    echo "  ./run_system_tests.sh --flash          # run system tests (native)"
    echo "  ./run_system_tests_docker.sh --flash   # run system tests in Docker (portable)"
    echo "  ./run_load_tests_docker.sh --test LT001  # run load test in Docker"
    echo ""

    if [ "$OS" = "Linux" ]; then
        echo "If group changes were made, run: newgrp docker  (or log out/in)"
        echo ""
    fi
    if [ "$OS" = "Darwin" ]; then
        local coreutils_path
        coreutils_path="$(brew --prefix)/opt/coreutils/libexec/gnubin"
        echo "Add to your ~/.zshrc or ~/.bash_profile:"
        echo "  export PATH=\"$coreutils_path:\$PATH\""
        echo ""
    fi
}

main "$@"
