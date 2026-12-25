#!/usr/bin/env python3
# EmuCoreV project
# Copyright (C) 2026 EmuCoreV team
# SPDX-License-Identifier: GPL-2.0-or-later
"""A structure a game hands over has 32-bit pointers. A raw pointer, size_t or long in it is 8 bytes on the phone: every
field after it is read from the wrong place and its size never fits. SceKernelAllocMemBlockOpt was such a one: Uncharted
and others got no memory. Structures of the host itself, or used by empty functions only, are named in ALLOWED."""
from pathlib import Path
import re
import sys

ALLOWED = {
    'SceFiber': 'state of the host, the guest keeps only a handle',
    'SceFontNewLibParams': 'only empty functions take it, libpgf is loaded from the firmware',
}
FIELD = re.compile(r'^(?:(?:const\s+)?[\w:]+(?:\s+const)?\s*\*+\s*\w+(?:\[\w+\])?;|(?:size_t|long|unsigned long|uintptr_t|intptr_t|ptrdiff_t)\s+\w+)')
STRUCT = re.compile(r'\b(?:struct|union)\s+(_?(?:Sce(?!ne)|Psp2)\w*)\s*(?::[^{;]*)?\{')


def host_fields(source):
    for match in STRUCT.finditer(source):
        end, depth = match.end(), 1
        while depth and end < len(source):
            depth += (source[end] == '{') - (source[end] == '}')
            end += 1
        for line in source[match.end():end].split('\n'):
            line = re.sub(r'//.*', '', line).strip()
            if line.endswith(';') and '(' not in line and FIELD.match(line):
                yield match[1], line


assert list(host_fields('struct SceA {\n int size;\n const char *name;\n Ptr<int> good;\n};')) == [('SceA', 'const char *name;')]
core = Path(__file__).resolve().parents[4] / 'app/src/main/cpp/emucorev/ECV/ECV'
bad, files = [], 0
for path in sorted(core.rglob('*')):
    if path.suffix in ('.h', '.cpp') and 'external' not in path.parts:
        files += 1
        bad += [f'{path.relative_to(core)}: {name}: {line}' for name, line in host_fields(path.read_text(encoding='utf-8', errors='replace'))
            if name not in ALLOWED]
assert files > 300, 'the sources were not found'
if bad:
    sys.exit('host-sized fields in structures of the guest:\n' + '\n'.join(bad))
print(f'{files} files, no host-sized fields in structures of the guest')
