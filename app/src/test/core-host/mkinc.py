# EmuCoreV project / Copyright (C) 2026 EmuCoreV team
# Writes spirv_simplify_modules.inc from data/spirv_simplify/*.spvasm (spirv-as of the NDK): python mkinc.py
import glob, os, re, struct, subprocess, tempfile
here = os.path.dirname(os.path.abspath(__file__)); sdk = os.path.join(os.environ['LOCALAPPDATA'], 'Android', 'Sdk', 'ndk')
tool = sorted(glob.glob(os.path.join(sdk, '*', 'shader-tools', '*', 'spirv-as*')))[-1]
out = os.path.join(here, 'spirv_simplify_modules.inc'); old = open(out, encoding='utf-8').read(); text = old[:old.index('// registers.spvasm')] if '// registers.spvasm' in old else old
names = [n + '.spvasm' for n in re.findall(r'^// (\w+)\.spvasm', old, re.M)]
names += [n for n in sorted(os.listdir(os.path.join(here, 'data', 'spirv_simplify'))) if n not in names]
for n in names:
    with tempfile.TemporaryDirectory() as d:
        spv = os.path.join(d, 'a.spv'); subprocess.run([tool, '--target-env', 'vulkan1.1', os.path.join(here, 'data', 'spirv_simplify', n), '-o', spv], check=True)
        subprocess.run([tool.replace('spirv-as', 'spirv-val'), '--target-env', 'vulkan1.1', spv], check=n != 'unknown.spvasm')
        data = open(spv, 'rb').read()
    words = struct.unpack('<%dI' % (len(data) // 4), data)
    text += '// %s\nstatic const uint32_t k%s[] = {\n' % (n, ''.join(p.capitalize() for p in n[:-7].split('_')))
    text += '\n'.join('    ' + ' '.join('0x%08xu,' % x for x in words[i:i + 8]) for i in range(0, len(words), 8)) + '\n};\n\n'
open(out, 'w', encoding='utf-8', newline='\n').write(text.rstrip('\n') + '\n')
