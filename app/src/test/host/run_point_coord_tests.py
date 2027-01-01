#!/usr/bin/env python3
# EmuCoreV project
# Copyright (C) 2026 EmuCoreV team
# SPDX-License-Identifier: GPL-2.0-or-later
"""The textures of a point read a copy of gl_PointCoord. When OpenGL was deleted, the call that wrote this copy went with it: every point read one
corner of its texture, and the arrow of Uncharted, painted with round points, was empty; its head reads the place on the point itself and got nothing.
Runs the emission of the copy with a Builder that computes, and looks that both kinds of programs take it."""
from pathlib import Path
import os, re, shutil, subprocess, sys

root = Path(__file__).resolve().parents[4]
path = root / 'app/src/main/cpp/emucorev/ECV/ECV/shader/src/spirv_recompiler.cpp'
source = (subprocess.check_output(['git', 'show', 'HEAD:' + path.relative_to(root).as_posix()], cwd=root).decode('utf-8')
          if '--baseline' in sys.argv else path.read_text(encoding='utf-8')).replace('\r\n', '\n')
found = re.search(r'static spv::Id create_point_coord\(.*?\n\}\n', source, re.S)
inputs = source[source.index('static void create_fragment_inputs('):]
inputs = inputs[:inputs.index('\n}\n')]
sprite = re.search(r'\} else if \(is_sprite\) \{(.*?)\n            \} else', inputs, re.S)
for good, what in ((found, 'the copy of gl_PointCoord is not written where it is made'), ('coords[10] = { create_point_coord(' in inputs, 'the textures do not read the copy'),
                   (sprite and 'point_coord()' in sprite.group(1), 'a program that reads the place on the point itself does not get it')):
    if not good:
        print('FAIL ' + what)
        raise SystemExit(1)
body = found.group(0)
out = root / 'app/build/point-coord-probe'
out.mkdir(parents=True, exist_ok=True)
cpp = '''#include <cstdio>
#include <vector>
namespace spv { enum { StorageClassInput = 0, StorageClassPrivate = 1, DecorationBuiltIn, BuiltInPointCoord }; struct Id { float v[2] = {}; int slot = -1; }; enum { NoPrecision, StorageClassUniform, OpFSub, OpFMul, OpFAdd };
struct Builder { Id memory[4]; // 0 the input, 1 the copy, 2 runs, 3 flip
    Id createVariable(int, int kind, Id, const char *) { return { {}, kind }; } void addDecoration(Id, int, int) {}
    Id makeFloatType(int) { return {}; } Id makeVectorType(Id, int) { return {}; } Id makeIntConstant(int i) { return { { float(i) }, -1 }; }
    Id makeFloatConstant(float f) { return { { f, f }, -1 }; } Id createLoad(Id p, int) { return memory[p.slot]; } void createStore(Id v, Id p) { memory[p.slot] = v; }
    Id createCompositeExtract(Id v, Id, int i) { return { { v.v[i] }, -1 }; } Id createCompositeConstruct(Id, std::vector<Id> a) { return { { a[0].v[0], a[1].v[0] }, -1 }; }
    Id createBinOp(int op, Id, Id a, Id b) { return { { op == OpFSub ? a.v[0] - b.v[0] : op == OpFMul ? a.v[0] * b.v[0] : a.v[0] + b.v[0] }, -1 }; } }; }
enum { FRAG_UNIFORM_point_uv_runs = 2, FRAG_UNIFORM_point_flip_v = 3 };
struct TranslationState { spv::Id render_info_id; std::vector<spv::Id> interfaces; };
namespace utils { spv::Id create_access_chain(spv::Builder &, int, spv::Id, std::vector<spv::Id> i) { return { {}, int(i[0].v[0]) }; } }
''' + body + '''
int main() { int bad = 0, n = 0; const auto check = [&](float runs, float flip, float u, float v, float want_u, float want_v, const char *what) {
        spv::Builder b; b.memory[0] = { { u, v }, -1 }; b.memory[2] = { { runs }, -1 }; b.memory[3] = { { flip }, -1 };
        TranslationState t; create_point_coord(b, t); n++; if (t.interfaces.size() != 1) { bad++; std::puts("FAIL gl_PointCoord is not in the interface"); }
        if (b.memory[1].v[0] != want_u || b.memory[1].v[1] != want_v) { bad++; std::printf("FAIL %s: %g %g\\n", what, b.memory[1].v[0], b.memory[1].v[1]); } };
    check(1, 0, 0.25f, 0.75f, 0.25f, 0.75f, "POINT_01UV starts at the top"); check(1, 1, 0.25f, 0.75f, 0.25f, 0.25f, "POINT_10UV starts at the bottom"); check(0, 0, 0.25f, 0.75f, 0, 0, "POINT stands still");
    std::printf("%d checks, %d failures\\n", n, bad); return bad ? 1 : 0; }
'''
(out / 'probe.cpp').write_text(cpp, encoding='utf-8')
if os.name == 'nt' and Path('C:/msys64/ucrt64/bin').is_dir():
    os.environ['PATH'] = 'C:/msys64/ucrt64/bin;' + os.environ['PATH']
compiler = os.environ.get('CXX') or shutil.which('g++')
assert compiler, 'A host C++20 compiler is required'
subprocess.run([compiler, '-std=c++20', '-O0', str(out / 'probe.cpp'), '-o', str(out / 'probe.exe')], check=True)
result = subprocess.run([str(out / 'probe.exe')], capture_output=True, text=True, timeout=10)
print(result.stdout + result.stderr)
raise SystemExit(result.returncode)
