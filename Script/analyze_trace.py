#!/usr/bin/env python3
"""Read a metrics log and report per-maneuver trace statistics."""
import re, sys, math

TRACE = re.compile(
    r"\[trace\]\s+(?P<name>\S+)\s+t=\s*(?P<t>[0-9.]+)\s+pos=\(\s*(?P<x>-?[0-9.]+),\s*"
    r"(?P<y>-?[0-9.]+),\s*(?P<z>-?[0-9.]+)\)\s+spd=\s*(?P<spd>[0-9.]+)\s+vy=\s*(?P<vy>-?[0-9.]+)\s+"
    r"ground=(?P<g>\d)\s+slope=\s*(?P<slope>[0-9.]+)\s+probe=(?P<probe>\d)")

def load(path):
    out = {}
    for line in open(path):
        m = TRACE.search(line)
        if m:
            out.setdefault(m.group('name'), []).append(
                {k: (float(v) if k not in ('name','g','probe') else int(v))
                 for k, v in m.groupdict().items() if k != 'name'})
    return out

path = sys.argv[1] if len(sys.argv) > 1 else 'Cache/v3.log'
data = load(path)
print("=== airborne share ===")
for name, rows in data.items():
    air = sum(1 for r in rows if r['g'] == 0)
    print("  %-16s %4d/%-4d airborne" % (name, air, len(rows)))

print()
print("=== measured acceleration down a slope vs g*sin(slope), gravity 24 ===")
print("%-14s %5s %6s %5s %8s %9s %7s" % ("maneuver","t","spd","slope","dv/dt","g*sin","ratio"))
for name in ('land_steep', 'bowl_dive', 'ski_downhill'):
    rows = data.get(name, [])
    for i in range(4, len(rows) - 8, 8):
        a, b = rows[i], [r for r in rows[i+1:i+9] if r['t'] > rows[i]['t'] + 0.02]
        if not b: continue
        b = b[0]
        dt = b['t'] - a['t']
        if dt <= 0.02 or b['slope'] < 5: continue
        acc = (b['spd'] - a['spd']) / dt
        expect = 24.0 * math.sin(math.radians(b['slope']))
        print("%-14s %5.2f %6.1f %5.1f %8.1f %9.1f %7.2f"
              % (name, a['t'], a['spd'], b['slope'], acc, expect, acc / expect))
