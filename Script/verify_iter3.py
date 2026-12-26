#!/usr/bin/env python3
"""Iteration 3 automated verification suite for Nations Revenge."""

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


def check_level_invariants() -> None:
    print("\n=== [defense_base.json invariants] ===", flush=True)
    level_path = REPO_DIR / "Data" / "Levels" / "defense_base.json"
    with level_path.open("r", encoding="utf-8") as f:
        data = json.load(f)

    gen_hp = float(data["generator"]["health"])
    if not (3200.0 <= gen_hp <= 3500.0):
        raise AssertionError(f"Generator health {gen_hp} outside [3200, 3500]")
    print(f"OK   generator.health = {gen_hp:.0f} (in [3200, 3500])")

    raw_text = level_path.read_text(encoding="utf-8").lower()
    if "transmission" in raw_text:
        raise AssertionError("Out-of-scope Transmission Station found in defense_base.json")
    print("OK   zero Transmission Stations in defense_base.json")

    outposts_dump = json.dumps(data.get("outposts", [])).lower()
    stronghold_dump = json.dumps(data.get("stronghold", {})).lower()
    if "swarmer" in outposts_dump or "swarmer" in stronghold_dump:
        raise AssertionError("Swarmer must only appear in Home Base waves, not outposts/stronghold")

    swarmer_count = 0
    standard_count = 0
    for wave in data.get("waves", []):
        for sw in wave.get("smallWaves", []):
            cnt = int(sw.get("count", 0))
            if sw.get("type") == "swarmer":
                swarmer_count += cnt
            else:
                standard_count += cnt
    if swarmer_count <= 0 or standard_count <= 0 or swarmer_count < standard_count * 6:
        raise AssertionError(
            f"Expected ~10x swarmers vs standard in waves, got swarmer={swarmer_count}, standard={standard_count}"
        )
    print(f"OK   waves: swarmer={swarmer_count}, standard={standard_count} (base waves only)")


def check_rbfx_clean() -> None:
    print("\n=== [rbfx clean tree check] ===", flush=True)
    out = run_step("rbfx git status", ["git", "status", "--porcelain"], cwd=RBFX_DIR)
    if out.strip():
        raise AssertionError(f"/common/cr/gamedev/rbfx/rbfx has uncommitted edits:\n{out}")
    print("OK   /common/cr/gamedev/rbfx/rbfx is clean")


def check_bot_and_perf(output: str) -> None:
    print("\n=== [bot & perf summary assertions] ===", flush=True)
    bot_match = re.search(
        r"\[bot\] SUMMARY outcome=(\S+) time=([\d.]+)s waves=(\d+)/(\d+) kills=(\d+) live=(\d+) deaths=(\d+) gen=([\d.]+)%",
        output,
    )
    if not bot_match:
        raise AssertionError("Missing [bot] SUMMARY line in bot_test.sh output")

    outcome = bot_match.group(1)
    kills = int(bot_match.group(5))
    gen_pct = float(bot_match.group(8))
    if outcome not in ("WON", "TIMEOUT"):
        raise AssertionError(f"Unexpected bot outcome: {outcome}")
    if gen_pct <= 0.0:
        raise AssertionError(f"Generator destroyed (gen={gen_pct}%)")
    if kills <= 0:
        raise AssertionError(f"Expected kills > 0, got {kills}")
    print(f"OK   [bot] outcome={outcome}, kills={kills}, gen={gen_pct:.0f}%")

    perf_match = re.search(
        r"\[perf\] frames=(\d+) fps=([\d.]+) frame_ms\(avg=([\d.]+) p95=([\d.]+) max=([\d.]+)\) "
        r"phys_ms\(avg=([\d.]+) p95=([\d.]+) max=([\d.]+)\)",
        output,
    )
    if not perf_match:
        raise AssertionError("Missing [perf] summary line in bot_test.sh output")

    avg_frame_ms = float(perf_match.group(3))
    avg_phys_ms = float(perf_match.group(6))
    if avg_phys_ms >= 4.0:
        raise AssertionError(f"avgPhysMs {avg_phys_ms:.2f} >= 4.0 ms")
    if avg_frame_ms >= 35.0:
        raise AssertionError(f"avgFrameMs {avg_frame_ms:.2f} >= 35.0 ms")
    print(f"OK   [perf] avgFrameMs={avg_frame_ms:.2f} (< 35.0), avgPhysMs={avg_phys_ms:.2f} (< 4.0)")


def main() -> int:
    if not BINARY.is_file():
        print(f"FAIL: binary not found at {BINARY}", file=sys.stderr)
        return 1

    check_rbfx_clean()
    check_level_invariants()
    run_step("self-test", [str(BINARY), "--headless", "--self-test"])
    run_step("metrics.sh", [str(REPO_DIR / "Script" / "metrics.sh")])
    run_step("verify_metrics.py", ["python3", str(REPO_DIR / "Script" / "verify_metrics.py")])
    bot_out = run_step("bot_test.sh 360", [str(REPO_DIR / "Script" / "bot_test.sh"), "360"])
    check_bot_and_perf(bot_out)

    print("\nALL ITERATION 3 VERIFICATION CHECKS PASSED.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
