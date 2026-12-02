#!/usr/bin/env python3
# EmuCoreV project
# Copyright (C) 2026 EmuCoreV team
#
# This program is free software; you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation; either version 2 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License along
# with this program; if not, write to the Free Software Foundation, Inc.,
# 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
"""Checks the SignedZeroInfNanPreserve rule of the shader translator (features.preserve_float_nan).

    python -I tools/tests/check_nan_preserve_spv.py <shader cache dir without the rule> <shader cache dir with the rule>

Both directories hold the .spv files of the same program set (the replay's work/cache/shaders). Expected: a module without OpIsNan is
byte identical, a module with OpIsNan differs by exactly OpExtension + OpCapability + OpExecutionMode and nothing else. Exit 1 otherwise.
"""
import sys
import os
import struct
a, b = sys.argv[1], sys.argv[2]


def files(root):
    out = {}
    for d, _, fs in os.walk(root):
        for f in fs:
            if f.endswith('.spv'):
                out[f] = os.path.join(d, f)
    return out


def words(path):
    d = open(path, 'rb').read()
    i = d.find(b'\x03\x02\x23\x07')
    d = d[i:]
    return struct.unpack('<%dI' % (len(d) // 4), d[:len(d) // 4 * 4])


def instrs(w):
    i = 5
    out = []
    while i < len(w):
        n = w[i] >> 16
        out.append(tuple(w[i:i + n]))
        i += n
    return out


fa, fb = files(a), files(b)
print('base', len(fa), 'fix', len(fb), 'common', len(set(fa) & set(fb)))
same = diff = nan_ok = bad = 0
for k in sorted(set(fa) & set(fb)):
    wa, wb = words(fa[k]), words(fb[k])
    if wa == wb:
        same += 1
        has_isnan = any((x[0] & 0xFFFF) == 156 for x in instrs(wa))
        if has_isnan:
            print('has OpIsNan but identical', k)
            bad += 1
        continue
    diff += 1
    ia, ib = instrs(wa), instrs(wb)
    added = [x for x in ib if x not in ia]
    removed = [x for x in ia if x not in ib]
    ops = sorted(set(x[0] & 0xFFFF for x in added))
    has_isnan = any((x[0] & 0xFFFF) == 156 for x in ia)
    ok = has_isnan and not removed and set(ops) <= {10, 17, 16} and len(added) == 3
    if ok:
        nan_ok += 1
    else:
        bad += 1
        print('unexpected diff', k, 'added ops', ops, 'removed', len(removed), 'n added', len(added))
print('identical', same, 'changed', diff, 'changed exactly by +OpExtension +OpCapability +OpExecutionMode on OpIsNan modules', nan_ok, 'unexpected', bad)

sys.exit(1 if bad else 0)
