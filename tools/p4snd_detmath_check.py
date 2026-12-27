#!/usr/bin/env python3
"""Check the output of tools/p4snd_detmath_test.c (`--list [--old]`) against exact arithmetic.

For every `S <value bits> <limited bits>` line the exact value of the limiter is computed with Python's decimal module (90 digits, no libm) and rounded to
the nearest float; the line is correct when the bits are equal. `OS` lines (--old: the host's tanhf of the old mixer) are counted the same way.
With several files it also says whether their S lines (and the program's other output lines) are identical, which is the cross-platform claim.

  python tools/p4snd_detmath_check.py detmath-lx32.txt detmath-w64.txt ...
"""
import struct
import sys
from decimal import Decimal, getcontext

getcontext().prec = 90


def fbits_to_float(b):
    return struct.unpack('<f', struct.pack('<I', b))[0]


def float_bits(f):
    return struct.unpack('<I', struct.pack('<f', f))[0]


def nearest_float_bits(x):
    """The float nearest to the Decimal x (round half to even), by exact comparison of the two candidates."""
    f = struct.unpack('<f', struct.pack('<f', float(x)))[0]  # within an ulp: float(x) is a correctly rounded double
    b = float_bits(f)
    best = None
    for cand in (b - 1, b, b + 1):
        v = Decimal(fbits_to_float(cand))
        err = abs(v - x)
        key = (err, cand & 1)
        if best is None or key < best[0]:
            best = (key, cand)
    return best[1]


K = Decimal(fbits_to_float(float_bits(0.9)))  # 0.9f, exactly


def exact_limit_bits(xbits):
    """The exactly rounded y = K + (1 - K) tanh((x - K) / (1 - K)) for x > K = 0.9f, capped at 1 (the mixer's limiter)."""
    x = Decimal(fbits_to_float(xbits))
    room = 1 - K
    t = (x - K) / room
    if t >= 40:
        return float_bits(1.0)
    e = (2 * t).exp()
    y = K + room * ((e - 1) / (e + 1))
    return float_bits(1.0) if y >= 1 else nearest_float_bits(y)


def read(path):
    rows = {'S': {}, 'OS': {}}
    other = []
    for line in open(path, newline='').read().replace('\r\n', '\n').split('\n'):
        if line.split(' ')[0] in rows:
            k, s, f = line.split()
            rows[k][int(s, 16)] = int(f, 16)
        elif line.strip():
            other.append(line)
    return rows, other


def main(paths):
    ref = None
    for path in paths:
        rows, other = read(path)
        if rows['S']:
            badl = [x for x, y in rows['S'].items() if y != exact_limit_bits(x)]
            print('%s: limiter: %d values, p4snd_soft_limit differs from the exactly rounded value in %d' % (path, len(rows['S']), len(badl)))
            if rows['OS']:
                oldbad = [x for x in rows['OS'] if rows['OS'][x] != rows['S'].get(x)]
                oldex = [x for x in rows['OS'] if rows['OS'][x] != exact_limit_bits(x)]
                print('    old host tanhf limiter: differs from the new for %d of %d values, from the exact value for %d' % (len(oldbad), len(rows['OS']), len(oldex)))
        if ref is None:
            ref = (path, rows, other)
        else:
            same_s = rows['S'] == ref[1]['S']
            same_o = other == ref[2]
            print('    vs %s: S lines %s, summary lines %s' % (ref[0], 'identical' if same_s else 'DIFFER', 'identical' if same_o else 'DIFFER'))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
