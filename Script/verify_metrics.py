#!/usr/bin/env python3
"""Verify Milestone 2 movement physics invariants against Cache/metrics.json."""

import json
import pathlib
import sys


def main() -> int:
    default_path = pathlib.Path(__file__).resolve().parent.parent / "Cache" / "metrics.json"
    metrics_path = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else default_path

    if not metrics_path.is_file():
        print(f"FAIL: metrics file not found: {metrics_path}", file=sys.stderr)
        return 1

    with metrics_path.open("r", encoding="utf-8") as f:
        data = json.load(f)

    maneuvers_list = data.get("maneuvers", [])
    by_name = {m["name"]: m for m in maneuvers_list if "name" in m}

    failures = []

    if len(maneuvers_list) < 20:
        failures.append(f"Expected 20 maneuvers, got {len(maneuvers_list)}")

    def check(name: str, field: str, pred, msg: str) -> None:
        m = by_name.get(name)
        if m is None:
            failures.append(f"Missing maneuver '{name}'")
            return
        val = float(m[field])
        if not pred(val):
            failures.append(f"{name}.{field} = {val:.2f} failed invariant: {msg}")
        else:
            print(f"OK   {name}.{field} = {val:.2f} ({msg})")

    check("walk_straight", "endSpeed", lambda v: 6.5 <= v <= 7.5, "in [6.5, 7.5] m/s")
    check("ski_straight", "endSpeed", lambda v: v <= 7.05, "<= 7.05 m/s (no flat ski acceleration)")
    check("ski_downhill", "topSpeed", lambda v: v >= 24.0, ">= 24.0 m/s (uncapped downhill skiing)")
    check("jetpack_climb", "peakHeight", lambda v: 18.0 <= v <= 58.0, "in [18.0, 58.0] m (bounded climb)")
    check("land_skiing", "endSpeed", lambda v: v >= 25.0, ">= 25.0 m/s (momentum retention)")
    check("walk_steep", "distance", lambda v: v <= 1.0, "<= 1.0 m (slope limit enforced)")
    check("disc_jump", "peakHeight", lambda v: v >= 6.0, ">= 6.0 m (disc-jump impulse)")

    if failures:
        print("\nFAILED INVARIANTS:", file=sys.stderr)
        for err in failures:
            print(f"  - {err}", file=sys.stderr)
        return 1

    print(f"\nAll {len(maneuvers_list)} maneuvers and M2 movement invariants passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
