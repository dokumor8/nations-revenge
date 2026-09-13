#!/usr/bin/env bash
#
# Fast compile check for a single source file.
#
# Why this exists: subagents cannot safely use the shared build directory, and giving each of them a
# private build directory means recompiling the whole engine. This is the cheap middle ground — it
# reuses the compile flags of an existing build (every include path, define and standard) but stops
# after syntax checking, so it never writes into build/ and takes a second instead of minutes.
#
#   Script/check.sh Source/Movement/PlayerController.cpp
#   Script/check.sh tools/assetcook/assetcook.cpp
#
# It deliberately strips the engine's precompiled header. A check that keeps it is not trustworthy:
# the PCH transitively provides headers the real target never sees, so it can report success on code
# that does not compile. That mistake has already happened once in this project.
#
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(dirname "$SCRIPT_DIR")"
COMMANDS="$PROJECT_DIR/build/compile_commands.json"
FILE="${1:?usage: check.sh <source-file>}"

if [[ ! -f "$COMMANDS" ]]; then
    echo "No $COMMANDS yet. Run Script/build.sh once first." >&2
    exit 2
fi

exec python3 - "$COMMANDS" "$FILE" "$PROJECT_DIR" <<'NR_EOF'
import json, os, shlex, subprocess, sys

commands_path, target, project_dir = sys.argv[1], os.path.abspath(sys.argv[2]), sys.argv[3]
with open(commands_path) as handle:
    entries = json.load(handle)

# This build does not export compile commands for the game targets, so fall back to borrowing an
# engine translation unit's flags and adding the game's own include directory.
entry = next((e for e in entries if os.path.abspath(e["file"]) == target), None)
borrowed = False
if entry is None:
    stem = os.path.basename(target)
    entry = next((e for e in entries if os.path.basename(e["file"]) == stem), None)
if entry is None:
    entry = next((e for e in entries
                  if "/Source/Urho3D/" in e["file"] and e["file"].endswith(".cpp")), None)
    if entry is None:
        entry = next((e for e in entries if e["file"].endswith(".cpp")), None)
    borrowed = True
if entry is None:
    print("error: no usable compile command found in " + commands_path, file=sys.stderr)
    sys.exit(2)

args = list(entry["arguments"]) if "arguments" in entry else shlex.split(entry["command"])

cleaned, skip_next = [], False
for arg in args:
    if skip_next:
        skip_next = False
        continue
    if arg in ("-o", "-include"):
        skip_next = True
        continue
    if arg in ("-c", "-Winvalid-pch") or arg.startswith("-DURHO3D_PCH"):
        continue
    if arg.startswith("-o") and len(arg) > 2:
        continue
    cleaned.append(arg)

if borrowed:
    cleaned.append("-I" + project_dir + "/Source")
    cleaned.append('-DNR_PROJECT_ROOT="' + project_dir + '"')

cleaned += ["-fsyntax-only", target]

print("checking " + os.path.relpath(target, project_dir) +
      (" (borrowed engine flags)" if borrowed else "") + " ...")
result = subprocess.run(cleaned, cwd=entry.get("directory") or project_dir)
if result.returncode == 0:
    print("ok")
else:
    print("FAILED (exit %d)" % result.returncode, file=sys.stderr)
sys.exit(result.returncode)
NR_EOF
