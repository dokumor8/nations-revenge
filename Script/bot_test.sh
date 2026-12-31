#!/usr/bin/env bash
#
# Run the simple defender bot headlessly in fast-forward on the defense level
# and print the combat/balance summary line.
#
#   Script/bot_test.sh [RUN_SECONDS]
#
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(dirname "$SCRIPT_DIR")"
BINARY="$PROJECT_DIR/build/bin/NationsRevenge"
RUN_SECONDS="${1:-360}"
SEED="${2:-42}"

if [[ ! -x "$BINARY" ]]; then
    echo "Not built yet. Run Script/build.sh first." >&2
    exit 1
fi

cd "$PROJECT_DIR"
exec "$BINARY" --headless --level Levels/defense_base.json --bot --fast-forward 20 --run-seconds "$RUN_SECONDS" --seed "$SEED"
