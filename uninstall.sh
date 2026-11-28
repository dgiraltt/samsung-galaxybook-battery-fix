#!/bin/bash
# Uninstall galaxybook-battery-fix DKMS kernel module
set -euo pipefail

DKMS_NAME="galaxybook-battery-fix"
DKMS_VERSION="1.0"
MOD_NAME="galaxybook_battery_fix"

if [[ $EUID -ne 0 ]]; then
  echo "Please run with sudo: sudo bash $0"
  exit 1
fi

modprobe -r "${MOD_NAME}" 2>/dev/null || true
dkms remove "${DKMS_NAME}/${DKMS_VERSION}" --all 2>/dev/null || true
rm -rf "/usr/src/${DKMS_NAME}-${DKMS_VERSION}"
depmod -a "$(uname -r)"

echo "Uninstalled ${DKMS_NAME}/${DKMS_VERSION}."
