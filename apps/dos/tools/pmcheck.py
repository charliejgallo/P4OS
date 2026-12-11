#!/usr/bin/env python3
"""pmcheck.py <PM.TXT>: PMTEST.COM's results against what a 286 gives
(xthost -x 1024: 1 MB of extended memory)."""
import sys

WANT = {
    'E1': '0400', 'E2': '0000', 'E3': '0000',
    'A1': '0001', 'A2': '0000', 'A3': '0001', 'A4': '0000',
    'P1': '0001', 'P2': '0008', 'P3': '5AA5',
    'X1': '0001', 'X2': '0001', 'X3': '0000', 'X4': '0005', 'X5': '0028', 'X6': '0000', 'X7': '0000',
    'L1': '9300', 'L2': '00FF', 'L3': '0001',
    'R1': '003B', 'R2': '1234', 'R3': '0010', 'R4': None,      # R4: stack3_top, the symbol's
    'I1': '003B', 'I2': '0043', 'I3': '0001',
    'T1': 'BEEF', 'T2': '4000', 'T3': '0050', 'T4': '0030',
    'B1': '0000', 'B2': '5AA5',
    'D1': '0001', 'Q1': '0001', 'O1': '0001', 'C1': '006B', 'Z1': '0001',
    'Y1': '150E', 'Y2': '1111',
    'K1': '0001', 'K2': '00C0', 'K3': '0001', 'K4': '0000', 'M1': '0030', 'M2': '0001',
}

got = {}
for line in open(sys.argv[1], encoding='latin-1'):
    line = line.strip()
    if len(line) == 7 and line[2] == '=':
        got[line[:2]] = line[3:]
bad = 0
for k, w in WANT.items():
    g = got.get(k)
    if g is None or (w is not None and g != w):
        print('%s: %s, want %s' % (k, g, w))
        bad += 1
print('%d checks, %d wrong' % (len(WANT), bad))
sys.exit(1 if bad else 0)
