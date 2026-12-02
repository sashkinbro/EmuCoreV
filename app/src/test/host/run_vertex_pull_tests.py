#!/usr/bin/env python3
# EmuCoreV project
# Copyright (C) 2026 EmuCoreV team
"""Run the production vertex pulling code (shader/src/vertex_pull.cpp) against concrete guest memory.

A vertex attribute that Vulkan cannot fetch is read by the vertex shader from guest memory itself, as aligned 32-bit words. The shader
the translator emits is built by pull_vertex_elements(); this probe compiles the exact production bodies of get_read_only_uint_buffer()
and pull_vertex_elements() against a Builder that evaluates every operation on concrete numbers (conditional blocks are skipped like the
GPU skips them, memory reads outside the guest buffer are recorded) and compares each pulled element with the bytes of the memory.

Regression: the first word of an attribute at an address that is not a multiple of 4 was not read when the attribute's offset in the
stream was smaller than the misalignment, so the first bytes came out as 0 (Killzone Mercenary's visibility test proxies read a u16 index
from a stream whose base moves by 2 bytes per draw: every odd draw tested object 0 and never reported visible).
It is not a SPIR-V validator or a GPU execution test.
"""
from pathlib import Path
import os
import shutil
import subprocess

root = Path(__file__).resolve().parents[4]
core = root / 'app/src/main/cpp/emucorev/ECV/ECV'
out = root / 'app/build/vertex-pull-probe'
out.mkdir(parents=True, exist_ok=True)


def extract(source, marker):
    assert source.count(marker) == 1, f'production marker changed: {marker}'
    start = source.index(marker)
    opening = source.index('{', start)
    depth = 0
    for end in range(opening, len(source)):
        depth += (source[end] == '{') - (source[end] == '}')
        if depth == 0:
            return source[start:end + 1]
    raise AssertionError(f'unterminated production body: {marker}')


pull = (core / 'shader/src/vertex_pull.cpp').read_text()
read_only_buffer = extract(pull, 'static spv::Id get_read_only_uint_buffer(')
pull_elements = extract(pull, 'std::vector<spv::Id> pull_vertex_elements(')

cpp = r'''
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#include <vector>

namespace spv {
using Id = unsigned;
enum Op { OpULessThanEqual, OpIMul, OpIAdd, OpUGreaterThanEqual, OpISub, OpLogicalAnd, OpBitwiseAnd, OpUGreaterThan,
          OpShiftLeftLogical, OpShiftRightLogical, OpBitwiseOr, OpIEqual, OpSelect, OpBitcast };
enum StorageClass { StorageClassUniform, StorageClassPhysicalStorageBuffer, StorageClassFunction };
enum Decoration { DecorationArrayStride, DecorationBlock, DecorationNonWritable, DecorationOffset };
constexpr int NoPrecision = 0, SelectionControlMaskNone = 0, MemoryAccessAlignedMask = 2, ScopeMax = 0x7fffffff;

struct Val {
    uint32_t c[4] = {};
    uint64_t address = 0;
    int kind = 0; // 0 value, 1 uniform stream info, 2 function variable (address = variable index), 3 guest memory word
};

struct Builder {
    std::vector<Val> vals{ Val{} };
    std::vector<Val> variables;
    std::vector<bool> exec{ true };
    // the guest buffer the shader may read, and the stream info of the draw
    const uint8_t *memory = nullptr;
    uint64_t memory_base = 0, memory_size = 0;
    uint32_t info[4] = {};
    int out_of_range_reads = 0, misaligned_reads = 0;

    Id add(const Val &v) { vals.push_back(v); return static_cast<Id>(vals.size() - 1); }
    Id scalar(uint32_t v) { Val x; x.c[0] = v; return add(x); }
    Id makeUintType(int) { return 1; }
    Id makeVectorType(Id, int) { return 2; }
    Id makeBoolType() { return 3; }
    Id makeUintConstant(uint32_t v) { return scalar(v); }
    Id makeIntConstant(int v) { return scalar(static_cast<uint32_t>(v)); }
    Id makeRuntimeArray(Id) { return 4; }
    Id makeStructType(std::initializer_list<Id>, const char *) { return 5; }
    Id makePointer(StorageClass, Id) { return 6; }
    void addDecoration(Id, Decoration, int = 0) {}
    void addMemberName(Id, int, const char *) {}
    void addMemberDecoration(Id, int, Decoration, int = 0) {}

    Id createCompositeConstruct(Id, std::initializer_list<Id> parts) {
        Val x; int i = 0;
        for (Id p : parts) x.c[i++] = vals[p].c[0];
        return add(x);
    }
    Id createCompositeExtract(Id composite, Id, int index) { return scalar(vals[composite].c[index]); }
    Id createCompositeInsert(Id object, Id composite, Id, int index) { Val x = vals[composite]; x.c[index] = vals[object].c[0]; return add(x); }
    Id createBinOp(Op op, Id, Id a, Id b) {
        const uint32_t x = vals[a].c[0], y = vals[b].c[0];
        switch (op) {
        case OpULessThanEqual: return scalar(x <= y);
        case OpUGreaterThanEqual: return scalar(x >= y);
        case OpUGreaterThan: return scalar(x > y);
        case OpIMul: return scalar(x * y);
        case OpIAdd: return scalar(x + y);
        case OpISub: return scalar(x - y);
        case OpLogicalAnd: return scalar(x && y);
        case OpBitwiseAnd: return scalar(x & y);
        case OpBitwiseOr: return scalar(x | y);
        case OpIEqual: return scalar(x == y);
        case OpShiftLeftLogical: if (y >= 32) throw std::runtime_error("shift by 32 or more"); return scalar(x << y);
        case OpShiftRightLogical: if (y >= 32) throw std::runtime_error("shift by 32 or more"); return scalar(x >> y);
        default: throw std::runtime_error("binary op");
        }
    }
    Id createTriOp(Op, Id, Id condition, Id a, Id b) { return add(vals[condition].c[0] ? vals[a] : vals[b]); }
    Id createUnaryOp(Op, Id, Id a) { Val x; x.kind = 3; x.address = vals[a].c[0] | (static_cast<uint64_t>(vals[a].c[1]) << 32); return add(x); }
    Id createVariable(int, StorageClass, Id, const char *, Id initial) {
        variables.push_back(vals[initial]);
        Val x; x.kind = 2; x.address = variables.size() - 1;
        return add(x);
    }
    void createStore(Id value, Id pointer) {
        if (!exec.back()) return;
        if (vals[pointer].kind != 2) throw std::runtime_error("store target");
        variables[vals[pointer].address] = vals[value];
    }
    Id createLoad(Id pointer, int, int = 0, int = 0, int = 0) {
        const Val p = vals[pointer];
        if (p.kind == 1) { Val x; for (int i = 0; i < 4; i++) x.c[i] = info[i]; return add(x); }
        if (p.kind == 2) return add(variables[p.address]);
        if (p.kind == 3) {
            if (!exec.back()) return scalar(0); // not executed: the block of a false condition
            if (p.address % 4) { misaligned_reads++; return scalar(0xBAD0BAD0u); }
            if (p.address < memory_base || p.address + 4 > memory_base + memory_size) { out_of_range_reads++; return scalar(0xDEADBEEFu); }
            uint32_t word; std::memcpy(&word, memory + (p.address - memory_base), 4);
            return scalar(word);
        }
        throw std::runtime_error("load source");
    }
    struct If {
        Builder &b;
        If(Id condition, int, Builder &builder) : b(builder) { b.exec.push_back(b.exec.back() && b.vals[condition].c[0] != 0); }
        void makeEndIf() { b.exec.pop_back(); }
    };
};
} // namespace spv

namespace shader {
struct SpirvShaderParameters { int render_info_id = 1, stream_info_id = 2; };
}
namespace shader::usse::utils {
struct SpirvUtilFunctions { spv::Id buffer_address_uint_ro = 0; };
struct VertexPullRequest { uint32_t stream_slot; uint32_t offset; uint32_t stride; spv::Id element_index; uint32_t element_count; uint32_t element_size; };

spv::Id create_access_chain(spv::Builder &b, spv::StorageClass storage, spv::Id base, std::initializer_list<spv::Id>) {
    spv::Val p;
    if (storage == spv::StorageClassUniform) p.kind = 1;
    else if (storage == spv::StorageClassPhysicalStorageBuffer) { p = b.vals[base]; if (p.kind != 3) throw std::runtime_error("access chain base"); }
    else throw std::runtime_error("storage class");
    return b.add(p);
}
spv::Id add_uvec2_uint(spv::Builder &b, spv::Id vec, spv::Id value) {
    const uint64_t sum = (b.vals[vec].c[0] | (static_cast<uint64_t>(b.vals[vec].c[1]) << 32)) + b.vals[value].c[0];
    spv::Val x; x.c[0] = static_cast<uint32_t>(sum); x.c[1] = static_cast<uint32_t>(sum >> 32);
    return b.add(x);
}
''' + read_only_buffer + '\n' + pull_elements + r'''
} // namespace shader::usse::utils

int failures = 0, checks = 0;
void check(bool good, const char *message, int a = 0, int b = 0, int c = 0, int d = 0, int e = 0) {
    ++checks;
    if (!good) { ++failures; if (failures < 30) std::printf("FAIL %s (base+%d offset %d stride %d index %d size %d)\n", message, a, b, c, d, e); }
}

int main() {
    using namespace shader::usse::utils;
    uint8_t memory[512];
    for (int i = 0; i < 512; i++) memory[i] = static_cast<uint8_t>(i * 37 + 11);
    constexpr uint64_t memory_base = 0x10000000ull; // a mapping / ring allocation starts on an aligned address

    for (int base_in_memory : { 0, 1, 2, 3, 4, 6, 7, 18 })
    for (uint32_t element_size : { 1u, 2u, 4u })
    for (uint32_t element_count : { 1u, 2u, 3u, 4u })
    for (uint32_t stride : { 0u, 2u, 3u, 4u, 6u, 7u, 10u, 19u })
    for (uint32_t offset : { 0u, 1u, 2u, 3u, 5u, 11u })
    for (uint32_t index : { 0u, 1u, 3u }) {
        const uint32_t byte_count = element_count * element_size;
        if (stride != 0 && offset + byte_count > stride) continue;   // the attribute stays inside its record
        if (stride == 0 && index != 0) continue;
        const uint64_t stream = memory_base + base_in_memory;
        const uint64_t first = stream + static_cast<uint64_t>(index) * stride + offset;
        if (first + byte_count + 3 > memory_base + sizeof(memory)) continue;

        spv::Builder b;
        b.memory = memory; b.memory_base = memory_base; b.memory_size = sizeof(memory);
        b.info[0] = static_cast<uint32_t>(stream); b.info[1] = static_cast<uint32_t>(stream >> 32);
        b.info[2] = static_cast<uint32_t>(memory_base + sizeof(memory) - stream); // readable bytes from the start of the stream
        shader::SpirvShaderParameters params;
        SpirvUtilFunctions utils;
        VertexPullRequest request{ 0, offset, stride, b.scalar(index), element_count, element_size };
        const std::vector<spv::Id> elements = pull_vertex_elements(b, params, utils, request);

        check(elements.size() == element_count, "element count", base_in_memory, offset, stride, index, element_size);
        for (uint32_t e = 0; e < element_count && e < elements.size(); e++) {
            uint32_t expected = 0;
            std::memcpy(&expected, memory + (first - memory_base) + e * element_size, element_size);
            check(b.vals[elements[e]].c[0] == expected, "pulled element equals the guest bytes", base_in_memory, offset, stride, index, element_size);
        }
        check(b.out_of_range_reads == 0, "no word outside the guest buffer is read", base_in_memory, offset, stride, index, element_size);
        check(b.misaligned_reads == 0, "words are read at aligned addresses", base_in_memory, offset, stride, index, element_size);
    }

    // a pulled attribute past the readable range reads nothing and is 0
    {
        spv::Builder b;
        b.memory = memory; b.memory_base = memory_base; b.memory_size = sizeof(memory);
        b.info[0] = static_cast<uint32_t>(memory_base); b.info[1] = 0; b.info[2] = 8;
        shader::SpirvShaderParameters params;
        SpirvUtilFunctions utils;
        VertexPullRequest request{ 0, 0, 4, b.scalar(5), 1, 4 };
        const auto elements = pull_vertex_elements(b, params, utils, request);
        check(b.vals[elements[0]].c[0] == 0 && b.out_of_range_reads == 0, "an attribute outside the readable range is 0 and not read");
    }
    std::printf("%s exact production vertex pulling bodies: %d checks, %d failures\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
'''
(out / 'probe.cpp').write_text(cpp)
if os.name == 'nt' and Path('C:/msys64/ucrt64/bin').is_dir():
    os.environ['PATH'] = 'C:/msys64/ucrt64/bin;' + os.environ['PATH']
compiler = os.environ.get('CXX') or shutil.which('g++') or shutil.which('clang++')
assert compiler, 'A C++20 host compiler is required (set CXX)'
subprocess.run([compiler, '-std=c++20', '-O0', str(out / 'probe.cpp'), '-o', str(out / 'probe.exe')], check=True)
result = subprocess.run([str(out / 'probe.exe')], capture_output=True, text=True, timeout=30)
print(result.stdout + result.stderr)
(out / ('red.log' if result.returncode else 'green.log')).write_text(result.stdout + result.stderr)
raise SystemExit(result.returncode)
