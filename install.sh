#!/bin/bash
# Install galaxybook-battery-fix DKMS kernel module
set -euo pipefail

DKMS_NAME="galaxybook-battery-fix"
DKMS_VERSION="1.0"
MOD_NAME="galaxybook_battery_fix"
SRC_DIR="/usr/src/${DKMS_NAME}-${DKMS_VERSION}"
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
KVER="$(uname -r)"

if [[ $EUID -ne 0 ]]; then
  echo "Please run with sudo: sudo bash $0"
  exit 1
fi

if ! command -v dkms >/dev/null 2>&1; then
  echo "Error: dkms is not installed."
  echo "  Arch/CachyOS:  sudo pacman -S dkms"
  echo "  Ubuntu/Debian: sudo apt install dkms"
  echo "  Fedora:        sudo dnf install dkms"
  exit 1
fi

if [[ ! -d "/lib/modules/${KVER}/build" ]]; then
  echo "Error: kernel headers for ${KVER} not found at /lib/modules/${KVER}/build."
  echo "Install the headers package matching your running kernel and re-run."
  exit 1
fi

echo "Installing ${DKMS_NAME}/${DKMS_VERSION} via DKMS..."
dkms remove "${DKMS_NAME}/${DKMS_VERSION}" --all 2>/dev/null || true
rm -rf "${SRC_DIR}"
mkdir -p "${SRC_DIR}"
install -m 644 "${SCRIPT_DIR}/galaxybook_battery_fix.c" "${SRC_DIR}/"
install -m 644 "${SCRIPT_DIR}/Makefile" "${SRC_DIR}/"
install -m 644 "${SCRIPT_DIR}/dkms.conf" "${SRC_DIR}/"

dkms add "${DKMS_NAME}/${DKMS_VERSION}"
dkms build "${DKMS_NAME}/${DKMS_VERSION}"
dkms install "${DKMS_NAME}/${DKMS_VERSION}"
depmod -a "${KVER}"

echo "Loading ${MOD_NAME}..."
modprobe -r "${MOD_NAME}" 2>/dev/null || true
if ! modprobe "${MOD_NAME}"; then
  echo ""
  echo "Warning: modprobe ${MOD_NAME} failed."
  if command -v mokutil >/dev/null 2>&1 && mokutil --sb-state 2>/dev/null | grep -qi "enabled"; then
    echo "Secure Boot is enabled — ensure your DKMS MOK key is enrolled."
  fi
  exit 1
fi

echo ""
echo "Done! ${MOD_NAME} is installed and will auto-load on every boot."
echo "Verify with: dkms status ${DKMS_NAME} && dmesg | grep ${MOD_NAME}"
