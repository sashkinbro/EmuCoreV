// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

// What the JIT does instead of calling an import has to be what the export of the same name does.

#include <gtest/gtest.h>

#include <modules/import_code.h>

#include <cstring>
#include <map>

namespace {
constexpr uint32_t BASE = 0x1000;

struct Machine {
    std::map<uint32_t, uint8_t> memory;
    uint32_t r1 = 0;

    template <typename T>
    void put(uint32_t address, const T &object) {
        uint8_t bytes[sizeof(T)];
        std::memcpy(bytes, &object, sizeof(T));
        for (uint32_t i = 0; i < sizeof(T); i++)
            memory[address + i] = bytes[i];
    }
    uint32_t load(uint32_t address, int size) {
        uint32_t value = 0;
        for (int i = 0; i < size; i++)
            value |= static_cast<uint32_t>(memory.at(address + i)) << (8 * i);
        return value;
    }
    uint32_t run(uint32_t nid, uint32_t r0) {
        const ImportBody *const body = import_body(nid);
        EXPECT_NE(body, nullptr);
        uint32_t value = r0;
        for (int i = 0; i < body->step_count; i++) {
            const auto [op, operand] = body->steps[i];
            switch (op) {
            case ImportStep::Op::load8: value = load(value + operand, 1); break;
            case ImportStep::Op::load16: value = load(value + operand, 2); break;
            case ImportStep::Op::load32: value = load(value + operand, 4); break;
            case ImportStep::Op::shift_left: value <<= operand; break;
            case ImportStep::Op::shift_right: value >>= operand; break;
            case ImportStep::Op::bit_and: value &= operand; break;
            case ImportStep::Op::store_arg1: put(value + operand, r1); break;
            case ImportStep::Op::thread_id: value = 77; break;
            }
        }
        return body->returns ? value : r0;
    }
};
} // namespace

TEST(ImportCode, ProgramParameter) {
    SceGxmProgramParameter parameter{};
    parameter.category = SCE_GXM_PARAMETER_CATEGORY_SAMPLER;
    parameter.type = SCE_GXM_PARAMETER_TYPE_S32;
    parameter.component_count = 3;
    parameter.container_index = 14;
    parameter.semantic_index = 0x1B;
    parameter.array_size = 0x12345;
    parameter.resource_index = 0x23456;
    Machine m;
    m.put(BASE, parameter);
    EXPECT_EQ(m.run(0x1997DC17, BASE), static_cast<uint32_t>(parameter.category));
    EXPECT_EQ(m.run(0x7B9023C3, BASE), static_cast<uint32_t>(parameter.type));
    EXPECT_EQ(m.run(0xBD2998D1, BASE), 3u);
    EXPECT_EQ(m.run(0xBB58267D, BASE), 14u);
    EXPECT_EQ(m.run(0xB85CC13E, BASE), 0xBu);
    EXPECT_EQ(m.run(0xDBA8D061, BASE), 0x12345u);
    EXPECT_EQ(m.run(0x5C79D59A, BASE), 0x23456u);
}

TEST(ImportCode, Program) {
    SceGxmProgram program{};
    program.size = 0x111;
    program.parameter_count = 0x222;
    program.default_uniform_buffer_count = 0x333;
    program.program_flags = 0xFFFFFFFF;
    Machine m;
    m.put(BASE, program);
    EXPECT_EQ(m.run(0xBF5E2090, BASE), 0x111u);
    EXPECT_EQ(m.run(0xD5D5FCCD, BASE), 0x222u);
    EXPECT_EQ(m.run(0x8FA3F9C3, BASE), 0x333u * 4);
    EXPECT_EQ(m.run(0x04BB3C59, BASE), static_cast<uint32_t>(program.get_type()));
    program.program_flags = ~static_cast<uint32_t>(SCE_GXM_PROGRAM_FLAG_FRAGMENT);
    m.put(BASE, program);
    EXPECT_EQ(m.run(0x04BB3C59, BASE), static_cast<uint32_t>(program.get_type()));
}

TEST(ImportCode, PrecomputedStates) {
    Machine m;
    SceGxmPrecomputedVertexState vertex{};
    vertex.uniform_buffers = Ptr<UniformBuffer>(0x4000);
    SceGxmPrecomputedFragmentState fragment{};
    fragment.uniform_buffers = Ptr<UniformBuffer>(0x5000);
    m.put(BASE, vertex);
    m.put(BASE + 0x100, fragment);
    m.put(0x4000 + 4 * SCE_GXM_DEFAULT_UNIFORM_BUFFER_CONTAINER_INDEX, 0xAAAA0000u);
    m.put(0x5000 + 4 * SCE_GXM_DEFAULT_UNIFORM_BUFFER_CONTAINER_INDEX, 0xBBBB0000u);
    EXPECT_EQ(m.run(0xBE5A68EF, BASE), 0xAAAA0000u);
    EXPECT_EQ(m.run(0xCECB584A, BASE + 0x100), 0xBBBB0000u);

    m.r1 = 0x6000;
    EXPECT_EQ(m.run(0xB7626A93, BASE), BASE);
    m.r1 = 0x7000;
    EXPECT_EQ(m.run(0xF8952750, BASE), BASE);
    EXPECT_EQ(m.load(BASE + offsetof(GxmContextState, precomputed_vertex_state), 4), 0x6000u);
    EXPECT_EQ(m.load(BASE + offsetof(GxmContextState, precomputed_fragment_state), 4), 0x7000u);
}

TEST(ImportCode, OtherImportsAreCalled) {
    EXPECT_EQ(import_body(0x46E7BE7B), nullptr); // sceKernelLockLwMutex
}
