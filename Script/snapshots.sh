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

# 1. Lit bird's-eye overview of the 1x2 rectangular map (y=540 stays inside lighting Zone; --no-fog keeps full 2.5 km layout legible)
"$BINARY" --level "$LEVEL" --camera -560,540,-1200,0,15,150 --fov 82 --no-fog --frames 20 \
    --screenshot "$OUT_DIR/bird.png" >/dev/null

# 2. East ridge view looking across the central valley, outposts, and sky beacons
"$BINARY" --level "$LEVEL" --camera 420,180,-120,-40,25,180 --frames 20 \
    --screenshot "$OUT_DIR/ridge.png" >/dev/null

# 3. First-person player spawn view inside the Safe Respawn Room + player HUD + weapon viewmodel
"$BINARY" --level "$LEVEL" --frames 20 \
    --screenshot "$OUT_DIR/player_hud.png" >/dev/null

# 4. 1x2 Minimap open with Home Base A, Stronghold B, and Outpost markers
"$BINARY" --level "$LEVEL" --minimap --frames 20 \
    --screenshot "$OUT_DIR/minimap.png" >/dev/null

# 5. Loadout station menu open near BaseArmoryInner (armor switching + blueprint-gated weapons)
"$BINARY" --level "$LEVEL" --spawn -6,1.5,-904.5,0 --debug-menu --frames 25 \
    --screenshot "$OUT_DIR/station_menu.png" >/dev/null

# 6. Laser Rifle beam tracer + muzzle flash
"$BINARY" --level "$LEVEL" --spawn 0,1.5,-840,0 --debug-laser --frames 20 \
    --screenshot "$OUT_DIR/laser_shot.png" >/dev/null

# 7. Home Base perimeter sockets, manned wall turrets, and generator compound
"$BINARY" --level "$LEVEL" --camera -85,48,-755,0,4,-870 --frames 20 \
    --screenshot "$OUT_DIR/base_turrets.png" >/dev/null

echo "Snapshots written:"
ls -lh "$OUT_DIR"/*.png
