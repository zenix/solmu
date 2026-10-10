#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Jari Timonen
#
# SPDX-License-Identifier: Apache-2.0

# -----------------------------------------------------------------------------
# install.sh — Install dependencies for IoT Edge Gateway Config UI on Ubuntu
# -----------------------------------------------------------------------------
# Supported: Ubuntu 22.04 LTS (Jammy), 24.04 LTS (Noble), 26.04 LTS (and newer).
# Prerequisites: Docker 24+, Docker Compose v2 (plugin).
# Optional: add user to dialout for serial port access.
# -----------------------------------------------------------------------------

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

# --- helpers ---
log()   { echo "[install] $*"; }
warn()  { echo "[install] WARN: $*" >&2; }
die()   { echo "[install] ERROR: $*" >&2; exit 1; }

need_sudo() {
  if [[ $EUID -ne 0 ]] && ! sudo -n true 2>/dev/null; then
    die "This script needs sudo to install packages. Run: sudo $0 $*"
  fi
}

# --- detect OS ---
detect_os() {
  if [[ -f /etc/os-release ]]; then
    # shellcheck source=/dev/null
    . /etc/os-release
    OS_ID="${ID:-}"
    OS_VERSION_ID="${VERSION_ID:-}"
    OS_CODENAME="${VERSION_CODENAME:-}"
  else
    die "Cannot detect OS; /etc/os-release not found."
  fi
  # Use lsb_release for repo codename when available (e.g. noble for Ubuntu 24.04)
  if command -v lsb_release &>/dev/null; then
    OS_CODENAME="$(lsb_release -cs 2>/dev/null || true)"
  fi
  if [[ -z "$OS_CODENAME" && -f /etc/os-release ]]; then
    # shellcheck source=/dev/null
    OS_CODENAME="$(. /etc/os-release; echo "${VERSION_CODENAME:-$VERSION_ID}")"
  fi
  if [[ "$OS_ID" != "ubuntu" && "$OS_ID" != "debian" ]]; then
    warn "This script is intended for Ubuntu/Debian. You have: $OS_ID. Proceed at your own risk."
    read -r -p "Continue anyway? [y/N] " reply
    [[ "${reply,,}" == "y" || "${reply,,}" == "yes" ]] || exit 1
  fi
  log "Detected: $OS_ID ${OS_VERSION_ID:-} ${OS_CODENAME:+($OS_CODENAME)}"
}

# --- install Docker (official repo) ---
install_docker() {
  if command -v docker &>/dev/null && docker --version | grep -qE "24\.|2[5-9]\.|[3-9][0-9]\."; then
    log "Docker 24+ already installed: $(docker --version)"
    return 0
  fi
  if command -v docker &>/dev/null; then
    warn "Docker is installed but may be older than 24. Consider upgrading."
    read -r -p "Skip Docker install? [y/N] " reply
    [[ "${reply,,}" == "y" || "${reply,,}" == "yes" ]] && return 0
  fi

  need_sudo
  log "Installing Docker (official repository)..."

  apt-get update -qq
  apt-get install -y -qq --no-install-recommends \
    ca-certificates \
    curl \
    gnupg \
    lsb-release

  # Docker's official GPG key and repo (uses codename e.g. noble for Ubuntu 24.04)
  if [[ -z "${OS_CODENAME:-}" ]]; then
    die "Could not determine OS codename (e.g. noble). Install lsb-release or check /etc/os-release."
  fi
  install -d -m 0755 /etc/apt/keyrings
  curl -fsSL https://download.docker.com/linux/"$OS_ID"/gpg | gpg --dearmor -o /etc/apt/keyrings/docker.gpg
  chmod a+r /etc/apt/keyrings/docker.gpg
  echo \
    "deb [arch=$(dpkg --print-architecture) signed-by=/etc/apt/keyrings/docker.gpg] https://download.docker.com/linux/$OS_ID $OS_CODENAME stable" \
    | tee /etc/apt/sources.list.d/docker.list > /dev/null

  apt-get update -qq
  apt-get install -y -qq --no-install-recommends \
    docker-ce \
    docker-ce-cli \
    containerd.io \
    docker-buildx-plugin \
    docker-compose-plugin

  log "Docker installed: $(docker --version)"
  log "Docker Compose plugin: $(docker compose version 2>/dev/null || true)"
}

# --- ensure Docker Compose plugin is available ---
check_compose() {
  if ! docker compose version &>/dev/null; then
    die "Docker Compose plugin not found. Install docker-compose-plugin and ensure 'docker compose' works."
  fi
  log "Docker Compose: $(docker compose version)"
}

# --- add current user to docker group ---
add_user_docker() {
  [[ $EUID -eq 0 ]] && return 0
  if groups "$USER" | grep -q '\bdocker\b'; then
    log "User $USER already in group 'docker'."
    return 0
  fi
  need_sudo
  log "Adding $USER to group 'docker' (required to run Docker without sudo)."
  usermod -aG docker "$USER"
  log "Done. You must log out and back in (or run 'newgrp docker') for group changes to apply."
}

# --- optional: add user to dialout (serial port access) ---
add_user_dialout() {
  [[ $EUID -eq 0 ]] && return 0
  if groups "$USER" | grep -q '\bdialout\b'; then
    log "User $USER already in group 'dialout'."
    return 0
  fi
  need_sudo
  log "Adding $USER to group 'dialout' for serial port access (e.g. /dev/ttyUSB0)."
  usermod -aG dialout "$USER"
  log "Dialout group updated. Log out and back in for changes to apply."
}

# --- optional: create .env from .env.example ---
setup_env() {
  if [[ -f .env ]]; then
    log ".env already exists; leaving it unchanged."
    return 0
  fi
  if [[ -f .env.example ]]; then
    cp .env.example .env
    log "Created .env from .env.example. Edit .env to change ports or secrets."
  else
    warn ".env.example not found; .env was not created."
  fi
}

# --- main ---
main() {
  local do_dialout=""
  while getopts "d" opt; do
    case "$opt" in
      d) do_dialout="y" ;;
      *) echo "Usage: $0 [-d]" >&2
         echo "  -d  also add user to dialout group (serial port access)" >&2
         exit 1 ;;
    esac
  done

  log "IoT Edge Gateway Config UI — Ubuntu dependency installer"
  detect_os
  install_docker
  check_compose
  add_user_docker
  [[ -n "$do_dialout" ]] && add_user_dialout
  setup_env

  echo ""
  log "Installation complete."
  echo ""
  echo "Next steps:"
  echo "  1. Log out and back in (or run: newgrp docker) so the 'docker' group takes effect."
  echo "  2. Start the stack:  docker compose up --build"
  echo "  3. Open the UI:      http://localhost:3000"
  echo "  4. API docs:         http://localhost:8000/docs"
  echo ""
  echo "For development with hot-reload:"
  echo "  docker compose -f docker-compose.yml -f docker-compose.override.yml up --build"
  echo ""
  if [[ -z "$do_dialout" ]]; then
    echo "To add serial port access later, run:  sudo $0 -d"
    echo ""
  fi
}

main "$@"
