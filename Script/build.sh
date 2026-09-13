#!/usr/bin/env bash
#
# Configure and build the game.
#   Script/build.sh              # RelWithDebInfo
#   Script/build.sh Release      # optimised
#   Script/build.sh Debug fresh  # wipe the build directory first
#
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(dirname "$SCRIPT_DIR")"
BUILD_TYPE="${1:-RelWithDebInfo}"
BUILD_DIR="$PROJECT_DIR/build"

if [[ "${2:-}" == "fresh" ]]; then
    echo "Removing $BUILD_DIR"
    rm -rf "$BUILD_DIR"
fi

cmake -S "$PROJECT_DIR" -B "$BUILD_DIR" -G Ninja -DCMAKE_BUILD_TYPE="$BUILD_TYPE"
cmake --build "$BUILD_DIR" -j"$(nproc)"
echo
echo "Built: $BUILD_DIR/bin/NationsRevenge"
