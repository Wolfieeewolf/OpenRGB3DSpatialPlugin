#!/usr/bin/env bash
# Linux build for the release pipelines.
# Usage: ./scripts/build-plugin.sh
set -euo pipefail
cd "$(dirname "$0")/.."

export QT_SELECT=qt6
QMAKE="$(command -v qmake6 || command -v qmake-qt6 || command -v qmake)"
"$QMAKE" OpenRGB3DSpatialPlugin.pro PREFIX=/usr CONFIG+=release CONFIG-=debug_and_release
make -j"$(nproc)"
