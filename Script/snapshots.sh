#!/usr/bin/env bash
#
# Capture a standard set of visual regression screenshots into Cache/snapshots/.
# Needs a display (windowed OpenGL).
#
#   Script/snapshots.sh [LEVEL]
#
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(dirname "$SCRIPT_DIR")"
BINARY="$PROJECT_DIR/build/bin/NationsRevenge"
LEVEL="${1:-Levels/defense_base.json}"
OUT_DIR="$PROJECT_DIR/Cache/snapshots"

if [[ ! -x "$BINARY" ]]; then
    echo "Not built yet. Run Script/build.sh first." >&2
    exit 1
fi

mkdir -p "$OUT_DIR"
cd "$PROJECT_DIR"

echo "Capturing snapshots for $LEVEL -> $OUT_DIR"

# 1. Lit bird's-eye overview of the base and surrounding terrain (y=520 stays inside lighting Zone)
"$BINARY" --level "$LEVEL" --camera 0,520,-340,0,10,0 --frames 20 \
    --screenshot "$OUT_DIR/bird.png" >/dev/null

# 2. Hovering above the base looking out down the curved East valley
"$BINARY" --level "$LEVEL" --camera 0,35,0,420,10,20 --frames 20 \
    --screenshot "$OUT_DIR/hover_east.png" >/dev/null

# 3. NE hillside ridge looking across the base basin and valleys
"$BINARY" --level "$LEVEL" --camera 340,95,300,0,10,0 --frames 20 \
    --screenshot "$OUT_DIR/ridge.png" >/dev/null

# 4. First-person player spawn view + player HUD
"$BINARY" --level "$LEVEL" --frames 20 \
    --screenshot "$OUT_DIR/player_hud.png" >/dev/null

# 5. Minimap open
"$BINARY" --level "$LEVEL" --minimap --frames 20 \
    --screenshot "$OUT_DIR/minimap.png" >/dev/null

# 6. Loadout station menu open near the armory
"$BINARY" --level "$LEVEL" --spawn -12,1.5,6.5,0 --debug-menu --frames 25 \
    --screenshot "$OUT_DIR/station_menu.png" >/dev/null

echo "Snapshots written:"
ls -lh "$OUT_DIR"/*.png
