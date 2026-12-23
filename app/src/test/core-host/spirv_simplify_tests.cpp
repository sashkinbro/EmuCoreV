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

// shader/spirv_simplify.h: what is left of a module the translator wrote.
// That the result computes the same is checked by the shader tools (every USSE instruction against a reference interpreter).

#include <gtest/gtest.h>

#include <shader/spirv_simplify.h>

#include <SPIRV/spirv.hpp>

#include <map>
#include <set>

#include "spirv_simplify_modules.inc"

namespace {

template <size_t N>
std::vector<uint32_t> module_of(const uint32_t (&words)[N]) {
    return { words, words + N };
}

std::map<uint32_t, int> count_ops(const std::vector<uint32_t> &code) {
    std::map<uint32_t, int> ops;
    for (size_t pc = 5; pc < code.size(); pc += code[pc] >> 16) {
        if ((code[pc] >> 16) == 0)
            break;
        ops[code[pc] & 0xFFFFu]++;
    }
    return ops;
}

int private_variables(const std::vector<uint32_t> &code) {
    int count = 0;
    for (size_t pc = 5; pc < code.size(); pc += code[pc] >> 16)
        count += (code[pc] & 0xFFFFu) == spv::OpVariable && code[pc + 3] == spv::StorageClassPrivate;
    return count;
}

} // namespace

TEST(SpirvSimplify, RegistersAndFunctionsDisappear) {
    auto code = module_of(kRegisters);
    shader::SimplifyStats stats;
    ASSERT_TRUE(shader::simplify_spirv(code, {}, &stats)) << stats.refused;
    auto ops = count_ops(code);
    EXPECT_EQ(private_variables(code), 0);
    EXPECT_EQ(ops[spv::OpFunction], 1);
    EXPECT_EQ(ops[spv::OpFunctionCall], 0);
    EXPECT_EQ(ops[spv::OpBitcast], 0); // the halves never become a word
    EXPECT_LT(stats.instructions_after, stats.instructions_before);
    EXPECT_EQ(ops[spv::OpSelect], 4); // both saturations, an unknown texture may return anything
    EXPECT_EQ(ops[spv::OpBranchConditional], 1);
}

TEST(SpirvSimplify, AHalfIsSaturatedOnlyWhereItCanOverflow) {
    auto code = module_of(kRegisters);
    shader::SimplifyOptions options;
    options.bounded_set = 3;
    options.bounded_bindings = 1u << 2;
    ASSERT_TRUE(shader::simplify_spirv(code, options));
    EXPECT_EQ(count_ops(code)[spv::OpSelect], 2); // the product with an unknown factor

    // another texture is the bounded one
    code = module_of(kRegisters);
    options.bounded_bindings = 1u << 3;
    ASSERT_TRUE(shader::simplify_spirv(code, options));
    EXPECT_EQ(count_ops(code)[spv::OpSelect], 4);
}

TEST(SpirvSimplify, AConstantKnownToBeFalseTakesItsBranchAway) {
    auto code = module_of(kRegisters);
    shader::SimplifyOptions options;
    options.false_constants = 1u << 2;
    ASSERT_TRUE(shader::simplify_spirv(code, options));
    auto ops = count_ops(code);
    EXPECT_EQ(ops[spv::OpBranchConditional], 0);
    EXPECT_EQ(ops[spv::OpSpecConstantFalse], 0);
    EXPECT_EQ(ops[spv::OpSelectionMerge], 0);
}

TEST(SpirvSimplify, OnlyWhatALoopChangesGoesAroundIt) {
    auto code = module_of(kLoop);
    ASSERT_TRUE(shader::simplify_spirv(code));
    auto ops = count_ops(code);
    EXPECT_EQ(ops[spv::OpLoopMerge], 1);
    EXPECT_EQ(ops[spv::OpPhi], 1);
    EXPECT_EQ(ops[spv::OpFAdd], 1);
    EXPECT_EQ(private_variables(code), 0);
}

// The Adreno driver refuses the whole pipeline when two halves are read as one float directly; through a uint it takes them.
TEST(SpirvSimplify, TwoHalvesBecomeAFloatThroughAWord) {
    auto code = module_of(kWords);
    ASSERT_TRUE(shader::simplify_spirv(code));
    std::map<uint32_t, uint32_t> type_of; // id -> type
    std::set<uint32_t> floats, half_pairs;
    uint32_t half = 0;
    int through_a_word = 0;
    for (size_t pc = 5; pc < code.size(); pc += code[pc] >> 16) {
        const uint32_t op = code[pc] & 0xFFFFu;
        if (op == spv::OpTypeFloat && code[pc + 2] == 32)
            floats.insert(code[pc + 1]);
        else if (op == spv::OpTypeFloat)
            half = code[pc + 1];
        else if (op == spv::OpTypeVector && code[pc + 2] == half && code[pc + 3] == 2)
            half_pairs.insert(code[pc + 1]);
        else if (op == spv::OpBitcast || op == spv::OpFConvert || op == spv::OpCompositeConstruct)
            type_of[code[pc + 2]] = code[pc + 1];
        if (op == spv::OpBitcast && floats.contains(code[pc + 1])) {
            EXPECT_FALSE(half_pairs.contains(type_of[code[pc + 3]]));
            through_a_word++;
        }
    }
    EXPECT_EQ(through_a_word, 1);
}

TEST(SpirvSimplify, BitFieldsAtAFixedPlaceAreParts) {
    auto code = module_of(kWords);
    ASSERT_TRUE(shader::simplify_spirv(code));
    auto ops = count_ops(code);
    EXPECT_EQ(ops[spv::OpBitFieldInsert], 0);
    EXPECT_EQ(ops[spv::OpBitFieldUExtract], 0);
}

TEST(SpirvSimplify, AnUnknownInstructionLeavesTheModuleAlone) {
    const auto before = module_of(kUnknown);
    auto code = before;
    shader::SimplifyStats stats;
    EXPECT_FALSE(shader::simplify_spirv(code, {}, &stats));
    EXPECT_NE(stats.refused, nullptr);
    EXPECT_EQ(code, before);

    // nor does a broken one do harm
    for (size_t size = 0; size < before.size(); size += 7) {
        code.assign(before.begin(), before.begin() + size);
        const auto cut = code;
        if (!shader::simplify_spirv(code))
            EXPECT_EQ(code, cut);
    }
}
