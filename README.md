# Nations Revenge

A single-player FPS on [rbfx](https://github.com/rbfx/rbfx): jetpack-and-ski movement, enemy bases
you can attack from any direction, and a loadout you choose at physical stations in the level.

Design and planning live in `../planning`.

## Build

Requirements: CMake 3.25+, Ninja, a C++17 compiler (GCC or Clang), and the rbfx checkout next to
this repository (default `../../rbfx`, override with `-DRBFX_DIR=...`).

```bash
Script/build.sh                  # configure + build (RelWithDebInfo)
Script/build.sh Release          # optimised
Script/build.sh Debug fresh      # wipe the build directory first
```

The first build compiles the engine and takes several minutes; afterwards only the game recompiles.

## Run

```bash
Script/run.sh
Script/run.sh --level Levels/_dev_sandbox.json
Script/run.sh --headless --screenshot Cache/shot.png --frames 120
```

Controls (Tribes-like): `W A S D` move, **`SPACE`** ski (hold), **right mouse** jetpack (hold),
`LCTRL` jump, mouse look, `ESC` release the cursor, `R` return to spawn, `F1` toggle the readout.

Note that `KEY_SHIFT` in this engine is `SDLK_LSHIFT`, so a right-shift binding silently does
nothing — one reason the bindings avoid modifier keys.

## Movement metrics

The tuning harness for the movement pillar. It replays fixed maneuvers headlessly and reports the
numbers the design documents specify as feel targets.

```bash
Script/metrics.sh                  # view-directed thrust
Script/metrics.sh VerticalThrust   # the other jetpack model
```

The report is written to `Cache/metrics-<model>.json` and printed as a table in the log. Running it
before and after a tuning change is the point: the difference is the effect of the change.

## Layout

```
Source/
    Main.cpp            engine parameters and command line
    Game.{h,cpp}        scene, level, player, run modes
    Core/               tuning constants, collision layers, runtime materials
    Input/              player intent, from keyboard or from a script
    Movement/           the ski/jetpack player controller
    World/              level files and level geometry
    Ui/                 debug overlay
    Test/               maneuvers and the metrics harness
Data/Levels/            level files (JSON)
tools/assetcook/        headless .glb -> .mdl converter (asset pipeline)
Script/                 build, run, metrics
```

All movement numbers live in one file: `Source/Core/Tuning.h`.
