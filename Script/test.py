#!/usr/bin/env python3
"""Unified test runner for Nations Revenge.

Usage:
  Script/test.py                  # Fast default: level sanity + C++ self-tests + movement metrics
  Script/test.py --filter combat  # Run only matching C++ self-test domain/suite (<1s)
  Script/test.py --full           # Fast suite + 360s headless bot/perf check + rbfx clean check
  Script/test.py --visual         # Also capture visual regression snapshots (needs display)
"""

import argparse
import json
import pathlib
import re
import subprocess
import sys


REPO_DIR = pathlib.Path(__file__).resolve().parent.parent
RBFX_DIR = pathlib.Path("/common/cr/gamedev/rbfx/rbfx")
BINARY = REPO_DIR / "build" / "bin" / "NationsRevenge"


def run_step(name: str, cmd: list[str], cwd: pathlib.Path = REPO_DIR) -> str:
    print(f"\n=== [{name}] {' '.join(cmd)} ===", flush=True)
    proc = subprocess.run(
        cmd,
        cwd=str(cwd),
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
    )
    print(proc.stdout, end="", flush=True)
    if proc.returncode != 0:
        raise RuntimeError(f"{name} exited with code {proc.returncode}")
    return proc.stdout


def check_levels() -> None:
    """Generic structural sanity checks on all Data/Levels/*.json (no brittle balance hardcodes)."""
    print("\n=== [level JSON sanity] ===", flush=True)
    levels_dir = REPO_DIR / "Data" / "Levels"
    level_files = sorted(levels_dir.glob("*.json"))
    if not level_files:
        raise AssertionError(f"No level JSONs found in {levels_dir}")

    for path in level_files:
        with path.open("r", encoding="utf-8") as f:
            data = json.load(f)
        if not isinstance(data, dict) or not data.get("name"):
            raise AssertionError(f"{path.name}: missing top-level 'name'")

        # Ensure swarmers never appear inside outposts or stronghold garrisons.
        for key in ("outposts", "stronghold"):
            if "swarmer" in json.dumps(data.get(key, {})).lower():
                raise AssertionError(f"{path.name}: swarmer must only appear in base attack waves, not {key}")

        # Validate any LaunchPads have positive speed and non-zero direction.
        for pad in data.get("launchPads", []):
            speed = float(pad.get("speed", 0.0))
            direction = pad.get("direction", [0.0, 0.0, 0.0])
            dir_sq = sum(float(c) * float(c) for c in direction[:3]) if len(direction) >= 3 else 0.0
            if speed <= 0.0 or dir_sq <= 1e-6:
                raise AssertionError(f"{path.name}: invalid launchPad entry {pad}")

        print(f"OK   {path.name} ({data['name']})")


def check_rbfx_clean() -> None:
    print("\n=== [rbfx clean tree] ===", flush=True)
    if not RBFX_DIR.is_dir():
        print(f"SKIP {RBFX_DIR} not visible in current environment")
        return
    out = run_step("rbfx git status", ["git", "status", "--porcelain"], cwd=RBFX_DIR)
    if out.strip():
        raise AssertionError(f"{RBFX_DIR} has uncommitted edits:\n{out}")
    print(f"OK   {RBFX_DIR} is clean")


def check_bot_and_perf(output: str) -> None:
    print("\n=== [bot & perf budget] ===", flush=True)
    bot_match = re.search(
        r"\[bot\] SUMMARY outcome=(\S+) time=([\d.]+)s waves=(\d+)/(\d+) kills=(\d+) live=(\d+) deaths=(\d+) gen=([\d.]+)%",
        output,
    )
    if not bot_match:
        raise AssertionError("Missing [bot] SUMMARY line")
    outcome = bot_match.group(1)
    sim_time = float(bot_match.group(2))
    kills = int(bot_match.group(5))
    gen_pct = float(bot_match.group(8))
    if outcome not in ("WON", "TIMEOUT", "LOST") or kills < 20 or sim_time < 120.0:
        raise AssertionError(
            f"Bot soak check failed: outcome={outcome}, time={sim_time:.1f}s, kills={kills}, gen={gen_pct}%"
        )
    print(f"OK   [bot] outcome={outcome}, time={sim_time:.1f}s, kills={kills}, gen={gen_pct:.0f}%")

    perf_match = re.search(
        r"\[perf\] frames=(\d+) fps=([\d.]+) frame_ms\(avg=([\d.]+) p95=([\d.]+) max=([\d.]+)\) "
        r"phys_ms\(avg=([\d.]+) p95=([\d.]+) max=([\d.]+)\)",
        output,
    )
    if not perf_match:
        raise AssertionError("Missing [perf] summary line")
    fps = float(perf_match.group(2))
    avg_frame_ms = float(perf_match.group(3))
    avg_phys_ms = float(perf_match.group(6))
    if fps < 45.0 or avg_frame_ms > 22.5 or avg_phys_ms >= 4.0:
        raise AssertionError(
            f"Perf regression: fps={fps:.1f}, avgFrameMs={avg_frame_ms:.2f}, avgPhysMs={avg_phys_ms:.2f}"
        )
    print(f"OK   [perf] fps={fps:.1f}, avgFrameMs={avg_frame_ms:.2f}, avgPhysMs={avg_phys_ms:.2f}")


def main() -> int:
    ap = argparse.ArgumentParser(description="Run Nations Revenge test suite.")
    ap.add_argument("--filter", default="", help="Run only matching C++ self-test domain/suite (fast)")
    ap.add_argument("--full", action="store_true", help="Include 360s bot/perf stress test & rbfx check")
    ap.add_argument("--visual", action="store_true", help="Also run Script/snapshots.sh (needs display)")
    ap.add_argument("--bot-seconds", type=int, default=360, help="Bot simulation duration for --full")
    args = ap.parse_args()

    if not BINARY.is_file():
        print(f"FAIL: binary not found at {BINARY}. Run Script/build.sh first.", file=sys.stderr)
        return 1

    # Filtered mode: jump straight to the requested C++ self-test domain.
    if args.filter and not args.full and not args.visual:
        run_step(
            f"self-test:{args.filter}",
            [str(BINARY), "--headless", "--self-test", "--self-test-filter", args.filter],
        )
        print(f"\nFILTERED SELF-TESTS ('{args.filter}') PASSED.")
        return 0

    check_levels()
    cmd = [str(BINARY), "--headless", "--self-test"]
    if args.filter:
        cmd += ["--self-test-filter", args.filter]
    run_step("self-test", cmd)
    run_step("metrics.sh", [str(REPO_DIR / "Script" / "metrics.sh")])
    run_step("verify_metrics.py", ["python3", str(REPO_DIR / "Script" / "verify_metrics.py")])

    if args.full:
        check_rbfx_clean()
        bot_out = run_step(
            f"bot_test.sh {args.bot_seconds}",
            [str(REPO_DIR / "Script" / "bot_test.sh"), str(args.bot_seconds)],
        )
        check_bot_and_perf(bot_out)

    if args.visual:
        run_step("snapshots.sh", [str(REPO_DIR / "Script" / "snapshots.sh")])

    mode = "FULL" if args.full else "FAST"
    print(f"\nALL {mode} TESTS PASSED.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
