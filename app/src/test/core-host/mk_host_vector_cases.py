# EmuCoreV project / Copyright (C) 2026 EmuCoreV team
# Writes host_vector_cases.inc: Advanced SIMD instructions of the guest beside the one instruction of ARM64 that has to stand for each (dynarmic, ir/host_vector.h).
# Both come from the assembler of the NDK, never from the encodings in the translator: python mk_host_vector_cases.py
import glob, os, struct, subprocess, tempfile
here = os.path.dirname(os.path.abspath(__file__))
tools = os.path.dirname(sorted(glob.glob(os.path.join(os.environ['LOCALAPPDATA'], 'Android', 'Sdk', 'ndk', '*', 'toolchains', 'llvm', 'prebuilt', '*', 'bin', 'clang.exe')))[-1])
SAT, FP, SHORT = 1, 2, 4
cases = []  # guest text, host text, bit i: operand i of the IR is read in its lower half only, flags
V = lambda d: 16 + d // 2  # the guest's registers lie in V16-V31
def arr(n, q): return {8: ('8b', '16b'), 16: ('4h', '8h'), 32: ('2s', '4s'), 64: ('1d', '2d')}[n][q]
def reg(d, n, q): return 'd%d' % V(d) if n == 64 and not q else 'v%d.%s' % (V(d), arr(n, q))
def name(d, q): return 'q%d' % (d // 2) if q else 'd%d' % d
def add(g, h, lower=0, flags=0): to = h.split()[1].strip(','); cases.append((g, h, lower, flags | (SHORT if to[0] == 'd' or to.endswith(('.8b', '.4h', '.2s')) else 0)))
def same(g, h, n, flags=0, acc=False, qs=(0, 1)):
    for q in qs:
        for d, a, b in (((4, 10, 30), (4, 4, 6)) if q else ((4, 10, 30), (5, 11, 2), (7, 7, 7))):
            add('%s %s, %s, %s' % (g, name(d, q), name(a, q), name(b, q)), '%s %s, %s, %s' % (h, reg(d, n, q), reg(a, n, q), reg(b, n, q)), 0 if q else 7 if acc else 3, flags)
def two(g, h, n, x='', flags=0, acc=False, qs=(0, 1)):
    for q in qs:
        for d, a in ((4, 10), (6, 6)) + (() if q else ((5, 11), (3, 8))):
            add('%s %s, %s%s' % (g, name(d, q), name(a, q), x), '%s %s, %s%s' % (h, reg(d, n, q), reg(a, n, q), x), 0 if q else 3 if acc else 1, flags)
def long3(g, h, n, acc=False):
    for d, a, b in ((4, 10, 30), (4, 11, 31), (4, 10, 31), (4, 11, 4), (4, 5, 5)):
        up = a % 2 and b % 2; add('%s q%d, d%d, d%d' % (g, d // 2, a, b), '%s%s v%d.%s, v%d.%s, v%d.%s' % (h, '2' if up else '', V(d), arr(2 * n, 1), V(a), arr(n, up), V(b), arr(n, up)), 0 if up else 6 if acc else 3)
def long2(g, h, n, x=''):
    for d, a in ((4, 10), (4, 11), (4, 4), (4, 5)): add('%s q%d, d%d%s' % (g, d // 2, a, x), '%s%s v%d.%s, v%d.%s%s' % (h, '2' if a % 2 else '', V(d), arr(2 * n, 1), V(a), arr(n, a % 2), x), 0 if a % 2 else 1)
def wide(g, h, n):
    for d, a, b in ((4, 10, 30), (4, 4, 31)): add('%s q%d, q%d, d%d' % (g, d // 2, a // 2, b), '%s%s v%d.%s, v%d.%s, v%d.%s' % (h, '2' if b % 2 else '', V(d), arr(2 * n, 1), V(a), arr(2 * n, 1), V(b), arr(n, b % 2)), 0 if b % 2 else 2)
def narrow(g, h, n, k, flags=0):
    for d, a in ((4, 10), (5, 10), (6, 6)): add('%s d%d, q%d, #%d' % (g, d, a // 2, k), '%s v%d.%s, v%d.%s, #%d' % (h, V(d), arr(n // 2, 0), V(a), arr(n, 1), k), 0, flags)
def lane(g, h, n, acc):
    for a in (10, 11):
        for b in (2, 3):
            for i in range(64 // n):
                m = 'v%d.s[%d]' % (V(b), i + (2 if b % 2 else 0)) if n == 32 else 'v%d.%s' % (V(b), arr(n, a % 2))  # lanes of 16 bits: a register with that lane everywhere
                add('%s q2, d%d, d%d[%d]' % (g, a, b, i), '%s%s v18.%s, v%d.%s, %s' % (h, '2' if a % 2 else '', arr(2 * n, 1), V(a), arr(n, a % 2), m), 0 if a % 2 else 2 if acc else 1)
for u in 'su':
    for n in (8, 16, 32):
        t = '%s%d' % (u, n)
        same('vcgt.' + t, 'cmgt' if u == 's' else 'cmhi', n); same('vcge.' + t, 'cmge' if u == 's' else 'cmhs', n)
        same('vabd.' + t, u + 'abd', n); same('vaba.' + t, u + 'aba', n, acc=True)
        same('vpmax.' + t, u + 'maxp', n, qs=(0,)); same('vpmin.' + t, u + 'minp', n, qs=(0,))
        for g, h, a in (('vaddl', 'addl', 0), ('vsubl', 'subl', 0), ('vabdl', 'abdl', 0), ('vabal', 'abal', 1), ('vmull', 'mull', 0), ('vmlal', 'mlal', 1), ('vmlsl', 'mlsl', 1)): long3('%s.%s' % (g, t), u + h, n, bool(a))
        wide('vaddw.' + t, u + 'addw', n); wide('vsubw.' + t, u + 'subw', n)
        long2('vmovl.' + t, u + 'shll', n); cases[-4:] = [(g, h + ', #0', l, f) for g, h, l, f in cases[-4:]]
        for k in (1, n - 1): long2('vshll.' + t, u + 'shll', n, ', #%d' % k)
        if n > 8:
            for g, h, a in (('vmull', 'mull', 0), ('vmlal', 'mlal', 1), ('vmlsl', 'mlsl', 1)): lane('%s.%s' % (g, t), u + h, n, bool(a))
    for n in (8, 16, 32, 64):
        t = '%s%d' % (u, n)
        for k in (1, n // 2 + 1, n):
            for g, h, a in (('vshr', 'shr', 0), ('vsra', 'sra', 1), ('vrshr', 'rshr', 0), ('vrsra', 'rsra', 1)): two('%s.%s' % (g, t), u + h, n, ', #%d' % k, 0, bool(a))
        for k in (0, 3, n - 1):
            two('vqshl.' + t, u + 'qshl', n, ', #%d' % k, SAT)
            if u == 's': two('vqshlu.' + t, 'sqshlu', n, ', #%d' % k, SAT)
        if n > 8:
            for k in (1, 3, n // 2):
                narrow('vqshrn.' + t, u + 'qshrn', n, k, SAT); narrow('vqrshrn.' + t, u + 'qrshrn', n, k, SAT)
                if u == 's': narrow('vqshrun.' + t, 'sqshrun', n, k, SAT); narrow('vqrshrun.' + t, 'sqrshrun', n, k, SAT)
for n in (16, 32, 64):
    for k in (1, 3, n // 2): narrow('vshrn.i%d' % n, 'shrn', n, k); narrow('vrshrn.i%d' % n, 'rshrn', n, k)
    for g, h in (('vaddhn', 'addhn'), ('vsubhn', 'subhn'), ('vraddhn', 'raddhn'), ('vrsubhn', 'rsubhn')):
        for d in (4, 5): add('%s.i%d d%d, q5, q15' % (g, n, d), '%s v18.%s, v21.%s, v31.%s' % (h, arr(n // 2, 0), arr(n, 1), arr(n, 1)))
for n in (8, 16, 32): same('vtst.%d' % n, 'cmtst', n); same('vpadd.i%d' % n, 'addp', n, qs=(0,)); two('vneg.s%d' % n, 'neg', n); long2('vshll.i%d' % n, 'shll', n, ', #%d' % n)
long3('vmull.p8', 'pmull', 8); same('vorn', 'orn', 8)
same('vacge.f32', 'facge', 32, FP); same('vacgt.f32', 'facgt', 32, FP); same('vabd.f32', 'fabd', 32, FP); same('vpmax.f32', 'fmaxp', 32, FP, qs=(0,)); same('vpmin.f32', 'fminp', 32, FP, qs=(0,))
def words(lines, target, head):
    with tempfile.TemporaryDirectory() as d:
        s, o, b = (os.path.join(d, x) for x in ('a.s', 'a.o', 'a.bin')); open(s, 'w').write('\n'.join(head + lines) + '\n')
        subprocess.run([os.path.join(tools, 'clang.exe')] + target + ['-c', s, '-o', o], check=True); subprocess.run([os.path.join(tools, 'llvm-objcopy.exe'), '-O', 'binary', '-j', '.text', o, b], check=True)
        raw = open(b, 'rb').read(); assert len(raw) == 4 * len(lines), (len(raw), len(lines)); return raw
guest = words([c[0] for c in cases], ['--target=armv7a-none-eabi', '-mcpu=cortex-a9', '-mfpu=neon-fp16', '-mthumb'], ['.syntax unified', '.thumb', '.text'])
host = words([c[1] for c in cases], ['--target=aarch64-none-elf'], ['.text'])
out = '// EmuCoreV project\n// Copyright (C) 2026 EmuCoreV team\n// SPDX-License-Identifier: GPL-2.0-or-later\n\n// Written by mk_host_vector_cases.py: guest, host, word in memory, instruction, operands read in the lower half, flags\nstatic const HostVectorCase kCases[] = {\n'
for i, (g, h, l, f) in enumerate(cases): out += '    { "%s", "%s", 0x%08xu, 0x%08xu, %d, %d },\n' % (g, h, struct.unpack_from('<I', guest, 4 * i)[0], struct.unpack_from('<I', host, 4 * i)[0], l, f)
open(os.path.join(here, 'host_vector_cases.inc'), 'w', encoding='utf-8', newline='\n').write(out + '};\n'); print(len(cases), 'cases')
