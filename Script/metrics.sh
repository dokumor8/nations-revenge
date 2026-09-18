#!/usr/bin/env bash
#
# Run the movement metrics harness: replays the fixed maneuvers headlessly and writes a JSON report
# plus a readable table to the log.
#
#   Script/metrics.sh
#
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(dirname "$SCRIPT_DIR")"
BINARY="$PROJECT_DIR/build/bin/NationsRevenge"
OUT="$PROJECT_DIR/Cache/metrics.json"

if [[ ! -x "$BINARY" ]]; then
    echo "Not built yet. Run Script/build.sh first." >&2
    exit 1
fi

cd "$PROJECT_DIR"
mkdir -p "$PROJECT_DIR/Cache"
exec "$BINARY" --headless --level Levels/_dev_sandbox.json --metrics "$OUT" --fast-forward 40
