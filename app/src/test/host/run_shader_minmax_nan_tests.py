#!/usr/bin/env python3
# EmuCoreV project
# Copyright (C) 2026 EmuCoreV team
# SPDX-License-Identifier: GPL-2.0-or-later
"""Of a NaN and a number the minimum and the maximum of the console are the number (measured). SPIR-V's FMin / FMax leave it open which of the
two comes out: beams of Killzone were white, black or right, depending on what the GPU's compiler had made of the program. Runs the emission of
the float instructions with a Builder that refuses to answer what SPIR-V leaves open."""
from pathlib import Path
import os, re, shutil, subprocess, sys

root = Path(__file__).resolve().parents[4]
path = root / 'app/src/main/cpp/emucorev/ECV/ECV/shader/src/translator/alu.cpp'
source = (subprocess.check_output(['git', 'show', 'HEAD:' + path.relative_to(root).as_posix()], cwd=root).decode('utf-8')
          if '--baseline' in sys.argv else path.read_text(encoding='utf-8'))
source = source[source.index('USSETranslatorVisitor::do_alu_op('):]
out = root / 'app/build/shader-minmax-nan-probe'
out.mkdir(parents=True, exist_ok=True)
half = {n: re.search(r'case Opcode::VF16%s:\s*(return widen\(.*?;)' % n, source, re.S).group(1) for n in ('MIN', 'MAX')}
full = {n: re.search(r'case Opcode::V%s:\s*case Opcode::VF16%s: \{(.*?)break;' % (n, n), source, re.S).group(1) for n in ('MIN', 'MAX')}
cpp = '''#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <vector>
using Id = std::optional<float>; // nothing: SPIR-V does not say
enum { GLSLstd450FMin = 37, GLSLstd450FMax = 40, GLSLstd450NMin = 79, GLSLstd450NMax = 80 };
struct { Id createBuiltinCall(int, int, int ext, std::vector<Id> a) {
    const float x = *a[0], y = *a[1]; const bool least = ext == GLSLstd450FMin || ext == GLSLstd450NMin;
    if (std::isnan(x) || std::isnan(y)) return ext < GLSLstd450NMin ? Id() : std::isnan(x) ? Id(y) : Id(x);
    return least ? std::min(x, y) : std::max(x, y); } } m_b;
int type, source_type, std_builtins; float larger; struct Half { float v[2]; Id id(int i) const { return v[i]; } };
Id widen(Id v, float) { return v; }
''' + ''.join('''Id half_%s(float x, float y) { const Half h{ { x, y } }, *half = &h; %s }
Id full_%s(float x, float y) { Id vsrc1 = x, vsrc2 = y, result; %s return result; }
''' % (n, half[n], n, full[n]) for n in ('MIN', 'MAX')) + '''
int main() { int bad = 0, n = 0; const auto check = [&](Id got, float want, const char *what) { n++; if (!got || *got != want) { bad++; std::printf("FAIL %s: %s\\n", what, got ? "another number" : "left open"); } };
    for (const auto &[f, least, name] : { std::tuple{ half_MIN, true, "VF16MIN" }, { full_MIN, true, "VMIN" }, { half_MAX, false, "VF16MAX" }, { full_MAX, false, "VMAX" } }) {
        check(f(NAN, 0.5f), 0.5f, name); check(f(0.5f, NAN), 0.5f, name); check(f(2.0f, 3.0f), least ? 2.0f : 3.0f, name); check(f(-INFINITY, 3.0f), least ? -INFINITY : 3.0f, name); }
    std::printf("%d checks, %d failures\\n", n, bad); return bad ? 1 : 0; }
'''
cpp = cpp.replace('#include <optional>', '#include <optional>\n#include <tuple>')
(out / 'probe.cpp').write_text(cpp, encoding='utf-8')
if os.name == 'nt' and Path('C:/msys64/ucrt64/bin').is_dir():
    os.environ['PATH'] = 'C:/msys64/ucrt64/bin;' + os.environ['PATH']
compiler = os.environ.get('CXX') or shutil.which('g++')
assert compiler, 'A host C++20 compiler is required'
subprocess.run([compiler, '-std=c++20', '-O0', str(out / 'probe.cpp'), '-o', str(out / 'probe.exe')], check=True)
result = subprocess.run([str(out / 'probe.exe')], capture_output=True, text=True, timeout=10)
print(result.stdout + result.stderr)
raise SystemExit(result.returncode)
