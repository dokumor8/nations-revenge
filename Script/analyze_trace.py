#!/usr/bin/env python3
"""Read a metrics log and report trace statistics.

Usage:
    analyze_trace.py LOG [MANEUVER]

With no maneuver it reports the airborne share of every traced ride. With a maneuver it also reports
how smooth the vertical velocity is, which is how the upward vibration is measured: a character
tracking a slope has a smooth vy, one being dropped and re-lifted every frame has vy oscillating and
many direction changes in its step-to-step difference.
"""
import re, sys

TRACE = re.compile(
    r"\[trace\]\s+(?P<name>\S+)\s+t=\s*(?P<t>[0-9.]+)\s+pos=\(\s*(?P<x>-?[0-9.]+),\s*"
    r"(?P<y>-?[0-9.]+),\s*(?P<z>-?[0-9.]+)\)\s+spd=\s*(?P<spd>[0-9.]+)\s+vy=\s*(?P<vy>-?[0-9.]+)\s+"
    r"ground=(?P<g>\d)\s+slope=\s*(?P<slope>[0-9.]+)\s+probe=(?P<probe>\d)")


def load(path):
    out = {}
    for line in open(path):
        m = TRACE.search(line)
        if m:
            d = m.groupdict()
            rec = {k: float(v) for k, v in d.items()
                   if k in ('t', 'x', 'y', 'z', 'spd', 'vy', 'slope')}
            rec['g'] = int(d['g'])
            rec['probe'] = int(d['probe'])
            out.setdefault(d['name'], []).append(rec)
    return out


def smoothness(rows, key='vy'):
    """Direction changes in the step-to-step change of a series, ignoring noise below 0.05."""
    vy = [r[key] for r in rows]
    d = [vy[i + 1] - vy[i] for i in range(len(vy) - 1)]
    sign = [1 if x > 0.05 else (-1 if x < -0.05 else 0) for x in d]
    flips = sum(1 for i in range(1, len(sign))
                if sign[i] and sign[i - 1] and sign[i] != sign[i - 1])
    return flips, len(d)


data = load(sys.argv[1])
focus = sys.argv[2] if len(sys.argv) > 2 else None

if not focus:
    print("=== airborne share ===")
    for name, rows in data.items():
        air = sum(1 for r in rows if r['g'] == 0)
        print("  %-16s %4d/%-4d airborne" % (name, air, len(rows)))
    sys.exit(0)

rows = data.get(focus, [])
if not rows:
    print("no trace for", focus)
    sys.exit(1)

print("=== %s: %d traced frames ===" % (focus, len(rows)))
print("%6s %8s %8s %7s %7s %5s %6s" % ("t", "x", "y", "spd", "vy", "gnd", "slope"))
for r in rows[:45]:
    print("%6.2f %8.1f %8.1f %7.1f %7.1f %5d %6.1f"
          % (r['t'], r['x'], r['y'], r['spd'], r['vy'], r['g'], r['slope']))

flips, n = smoothness(rows, 'vy')
sflips, sn = smoothness(rows, 'spd')
print()
print("vy  direction changes: %d over %d steps" % (flips, n))
print("spd direction changes: %d over %d steps  (a sawtooth shows up here)" % (sflips, sn))
