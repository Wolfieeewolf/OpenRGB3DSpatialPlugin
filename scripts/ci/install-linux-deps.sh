#!/usr/bin/env bash
# Install Linux build dependencies for the plugin CI image (Qt6).
# Usage: install-linux-deps.sh [6]
#
# When QT_AQT_VERSION is set (GitHub CI: 6.8.2, same as official pipeline
# OpenRGB / Effects Qt6 Windows+AppImage), Qt is installed via aqtinstall.
# Otherwise falls back to distro qt6-base-dev for local dev.
# Distro OpenRGB (Arch/Fedora) should use scripts/install-linux-user.sh instead.
set -euo pipefail

QT_MAJOR="${1:-6}"
if [ "$QT_MAJOR" != "6" ]; then
  echo "Only Qt6 builds are supported (got Qt${QT_MAJOR})"
  exit 1
fi

export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install -y -qq \
  build-essential \
  libusb-1.0-0-dev \
  libhidapi-dev \
  libpipewire-0.3-dev \
  libgl1-mesa-dev \
  libglu1-mesa-dev \
  patchelf \
  python3 \
  python3-pip \
  python3-venv

QT_AQT_VERSION="${QT_AQT_VERSION:-}"
QT_AQT_ARCH="${QT_AQT_ARCH:-linux_gcc_64}"
QT_INSTALL_DIR="${QT_INSTALL_DIR:-/opt/qt}"

if [ -n "$QT_AQT_VERSION" ]; then
  python3 -m pip install --quiet --break-system-packages aqtinstall 2>/dev/null \
    || python3 -m pip install --quiet aqtinstall
  python3 -m aqt install-qt linux desktop "$QT_AQT_VERSION" "$QT_AQT_ARCH" -m qtshadertools -O "$QT_INSTALL_DIR"

  QT_BIN_DIR="${QT_INSTALL_DIR}/${QT_AQT_VERSION}/gcc_64/bin"
  if [ ! -x "${QT_BIN_DIR}/qmake" ]; then
    QT_BIN_DIR="${QT_INSTALL_DIR}/${QT_AQT_VERSION}/linux_gcc_64/bin"
  fi
  if [ ! -x "${QT_BIN_DIR}/qmake" ]; then
    echo "aqtinstall did not produce qmake under ${QT_INSTALL_DIR}/${QT_AQT_VERSION}"
    exit 1
  fi
  export PATH="${QT_BIN_DIR}:${PATH}"
  echo "Qt ${QT_AQT_VERSION} installed via aqtinstall; qmake at ${QT_BIN_DIR}/qmake"
  qmake -v
else
  apt-get install -y -qq qt6-base-dev qt6-base-dev-tools qt6-base-private-dev qt6-shadertools-dev
fi
