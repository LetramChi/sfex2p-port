#!/usr/bin/env python3
"""Compares the RAM of several savestates (.pst) to find variables.

Usage:
  python tools/re/ramdiff.py --same 1,2,6 --diff 0,3,7 --same 3,4,5 \
      --dir build-release/saves/scph1001 [--lo 0x80130000 --hi 0x80200000] [--max 64]

--same A,B,C : the variable has the same value in those slots (can be repeated)
--diff X,Y   : in those slots its value differs from the first --same group
Prints address and value (byte) in each slot.
"""
import argparse, os, sys
sys.path.insert(0, os.path.dirname(__file__))
from pst import sections

ap = argparse.ArgumentParser()
ap.add_argument('--dir', default='build-release/saves/scph1001')
ap.add_argument('--same', action='append', default=[])
ap.add_argument('--diff', default='')
ap.add_argument('--lo', default='0x80130000')
ap.add_argument('--hi', default='0x80200000')
ap.add_argument('--max', type=int, default=255)
a = ap.parse_args()
groups = [[int(x) for x in g.split(',')] for g in a.same]
diff = [int(x) for x in a.diff.split(',')] if a.diff else []
slots = sorted({s for g in groups for s in g} | set(diff))
R = {}
for s in slots:
    p = [f for f in os.listdir(a.dir) if f.endswith(f'_slot{s:02d}.pst')][0]
    R[s] = sections(os.path.join(a.dir, p))[1][2]
lo, hi = int(a.lo, 16) & 0x1FFFFF, (int(a.hi, 16) & 0x1FFFFF) or 0x200000
for addr in range(lo, hi):
    v = {s: R[s][addr] for s in slots}
    if max(v.values()) > a.max: continue
    if any(len({v[s] for s in g}) != 1 for g in groups): continue
    ref = v[groups[0][0]] if groups else None
    if any(v[s] == ref for s in diff): continue
    print('0x%08X' % (0x80000000 + addr), ' '.join(f'{s}:{v[s]}' for s in slots))
