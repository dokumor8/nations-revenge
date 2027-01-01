# Nations Revenge

A single-player FPS on [rbfx](https://github.com/rbfx/rbfx): jetpack-and-ski movement, a base to
defend, and a loadout you choose at physical stations in the level.

Design and planning live in `../planning` — read `../planning/README.md` first.

## Build

Requirements: CMake 3.25+, Ninja, a C++17 compiler (GCC or Clang), and the rbfx checkout next to
this repository (default `../../rbfx`, override with `-DRBFX_DIR=...`).

```bash
Script/build.sh                  # configure + build (RelWithDebInfo)
Script/build.sh Release          # optimised
Script/build.sh Debug fresh      # wipe the build directory first
```

The first build compiles the engine and takes several minutes; afterwards only the game recompiles.
`Script/ccache.sh` keeps a project-local ccache in `Cache/ccache`.

## Run

```bash
Script/run.sh                                          # opens the main menu
Script/run.sh --level Levels/_dev_movement_lab.json    # 6-zone Movement Perfection Lab
Script/run.sh --level Levels/defense_base.json         # straight into the defense mission
Script/run.sh --level Levels/_dev_sandbox.json         # the movement metrics sandbox
```

A named `--level` skips the menu; `--menu` forces it back on.

## Controls

| key | action |
| --- | --- |
| `W A S D` | move |
| mouse | look |
| `SPACE` | ski (hold) |
| right mouse | jetpack (hold; small hop when pressed with zero fuel on ground); zoom while mounted on a turret |
| left mouse | fire |
| `Q` | swap weapon |
| `V` / `LEFT SHIFT` | on-foot zoom optics (`V` toggles, `LEFT SHIFT` holds; `2.4x` zoom + scaled aim sensitivity) |
| `B` | Base Recall (2.8 s channel interrupted by damage; teleports to Home Base, drops carried loot at origin for 5:00) |
| `E` | use a loadout station, build/upgrade an auto-turret socket, upgrade a Launch Pad (`Launch Pad T1->T2 [E]`), climb into / out of a gun emplacement, or swap to a new dropped weapon (carried weapons auto-refill when walked over) |
| `F` | repair pack (heals nearby Generator, Transmission Stations, Auto-Turrets, and Healing Beacons; 1.5x faster on Engineer) |
| `G` | deploy Healing Beacon (when unlocked from Support Outpost) |
| `T` | cycle unlocked Auto-Turret kit (`Pulse` / `Flak` / `Rail`) |
| `X` | dismantle looked-at friendly Auto-Turret (50% banked credit refund) |
| `Z` | third-person camera |
| `TAB` | minimap |
| `F1` | swap the HUD: player bars ↔ tuning readout |
| `F2` | record 5 s of movement telemetry |
| `F3` | toggle performance metrics overlay |
| `F4` | toggle **Live Movement Tuner** (`Up/Down` select, `Left/Right` adjust, `Ctrl` fine / `Alt` 4x, `Home`/`F9` reset, `Enter` save to `Cache/movement_tuning.json`, `F10` reload saved, `F11` random walk, `F12` reload saved + random walk) |
| `1`–`6` / `R` | *(Movement Perfection Lab)* teleport to Zones 1–6 (Flat, Clean Hills, Steep Valley, Rocky Mountains, 4x Fortress, Colosseum C↔D) and instantly retry the active trial |
| `BACKSPACE` | back to spawn |
| `ESC` | pause menu / release the cursor |

## Movement metrics

The tuning harness for the movement pillar. It replays fixed manoeuvres headlessly and reports
speeds, distances, peak heights and energy.

```bash
Script/metrics.sh
```

It writes `Cache/metrics.json` and prints a table. Runs use `--fast-forward`, so a minute of
simulation takes a couple of seconds; the numbers are identical either way. Run it before and after
a tuning change: the difference is the effect of the change.

`Script/analyze_trace.py LOG [MANEUVER]` reads a telemetry CSV (`--telemetry PATH`, or F2 in play)
and reports airborne share and velocity smoothness.

## Looking at things

```bash
Script/run.sh --level Levels/defense_base.json --screenshot Cache/shot.png --frames 90
Script/run.sh --level Levels/_dev_sandbox.json --screenshot Cache/basin.png --frames 25 --spawn 135,-31,-150,90
```

Screenshots need a window (a display is attached) — the game renders a few frames, writes the PNG
and quits. Useful flags: `--spawn x,y,z,yaw`, `--camera x,y,z,tx,ty,tz`, `--menu`, `--debug-menu`,
`--debug-turret`, `--minimap`, `--third-person`, `--hud player|debug`, `--run-seconds N`.
`--headless` runs the logic with no window; give it `--run-seconds N` so it ends itself (otherwise
bound it with `timeout`).

A level's waves are a script: the `waves` list in `Data/Levels/*.json` is a list of big waves (an
`at` time, `announce`, and a `smallWaves` list), each small wave naming its road (`from`), `count`,
`type` (`rookie`, `elite`, `heavy`, or `swarmer`), `weapon`, and optional `target` (`generator`,
`tx_sw`, or `tx_se`) — the gap between big waves is the breather (see `../planning/design.md`).

In `defense_base.json`, Home Base forms a defense triangle around the central **Generator** (critical
lose condition) and two outer **Transmission Stations** (`TX-SW`, `TX-SE`) powering base Auto-Turret
fire rates and long-range minimap radar. Tribes-style upgradeable **Launch Pads** at Home Base exits
add directional momentum onto your current speed for fast outbound valley launches (`[E]` to upgrade
`T1 -> T2 -> T3`). Five elevated flank **Outposts** (with defensive enemy turrets on Tier 2–3) award
**Carried** Credits and Blueprints/Modules that must be skied back inside
the Home Base courtyard to bank and activate; channeling Recall (`B`) or dying in the field drops
carried loot at the origin with a 5-minute retrieval window before source outposts restore. Loadout
stations offer three armor classes (**Pathfinder**, **Assault**, **Engineer**) and blueprint-gated
weapon upgrades. Distance fog parameters live in `Source/Core/Tuning.h` (`FogStart`, `FogEnd`,
height-fog toggles).

The HUD has two modes: the player HUD (default — health and fuel bars bottom left, Banked vs Carried
Credits/Blueprints, base structure triangle status, and weapon slots bottom right) and the tuning
readout; `F1` swaps them and `--hud debug` starts on the readout. Healing is gradual: stations and
dropped heal packs hand out healing cap that turns into health at `Tuning::HealingPerSecond` (the
pending cap is drawn behind the health fill).

## Checks

```bash
Script/check.sh Source/Movement/PlayerController.cpp   # fast syntax check of one file
Script/test.py                                         # fast suite: level sanity + C++ self-tests + movement metrics
Script/test.py --filter combat                         # run one C++ self-test domain (progression, combat, world, ui)
Script/test.py --full                                  # fast suite + 360s headless bot/perf stress test
Script/snapshots.sh                                    # capture visual regression PNGs (needs display)
```

Useful when you want to know a file compiles without touching the shared build directory. It borrows
the engine's flags, strips the precompiled header (which otherwise hides errors), and takes a second.

## Layout

```
Source/
    Main.cpp            engine parameters and command line
    Game.{h,cpp}        scene, level, player, modes (menu / play / pause / won / lost)
    Core/               Tuning.h, collision layers, runtime materials
    Input/              player intent, from the keyboard or from a script
    Movement/           the ski/jetpack player controller
    Combat/             weapons, damage, knockback, repair pack, CombatTuning.h
    Loadout/            armour, presets, stations and their menu
    World/              level files, terrain, structures, enemies, waves
    Ui/                 debug overlay, HUD messages, menu, minimap
    Test/               manoeuvres, metrics harness, and headless self-tests
Data/Levels/            level files (JSON)
tools/assetcook/        headless .glb -> .mdl converter (asset pipeline)
tools/blender/          headless asset generators
Script/                 build, run, metrics, checks
```

All movement numbers live in `Source/Core/Tuning.h`; all combat numbers in
`Source/Combat/CombatTuning.h`.
