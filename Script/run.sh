#!/usr/bin/env bash
#
# Launch the game. Extra arguments go to the executable, for example:
#   Script/run.sh --level Levels/_dev_sandbox.json
#   Script/run.sh --headless --level Levels/_dev_sandbox.json
#
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(dirname "$SCRIPT_DIR")"
BINARY="$PROJECT_DIR/build/bin/NationsRevenge"

if [[ ! -x "$BINARY" ]]; then
    echo "Not built yet. Run Script/build.sh first." >&2
    exit 1
fi

cd "$PROJECT_DIR"
exec "$BINARY" "$@"
