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

int stores_to_private(const std::vector<uint32_t> &code) {
    std::set<uint32_t> variables, chains;
    int count = 0;
    for (size_t pc = 5; pc < code.size(); pc += code[pc] >> 16) {
        const uint32_t op = code[pc] & 0xFFFFu;
        if (op == spv::OpVariable && code[pc + 3] == spv::StorageClassPrivate)
            variables.insert(code[pc + 2]);
        else if (op == spv::OpAccessChain && variables.contains(code[pc + 3]))
            chains.insert(code[pc + 2]);
        else if (op == spv::OpStore)
            count += chains.contains(code[pc + 1]);
    }
    return count;
}

// a product of a vector counts as many times as it has lanes
int lanes_of_products(const std::vector<uint32_t> &code) {
    std::map<uint32_t, int> width;
    int count = 0;
    for (size_t pc = 5; pc < code.size(); pc += code[pc] >> 16) {
        const uint32_t op = code[pc] & 0xFFFFu;
        if (op == spv::OpTypeVector)
            width[code[pc + 1]] = static_cast<int>(code[pc + 3]);
        else if (op == spv::OpFMul)
            count += width.contains(code[pc + 1]) ? width[code[pc + 1]] : 1;
    }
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

// Two texels of plain textures cannot leave a half together; two of the largest halves can, and a surface read through another format may hold them
TEST(SpirvSimplify, TexelsOfPlainTexturesAreWithinOne) {
    shader::SimplifyOptions options;
    options.bounded_set = 3;
    options.bounded_bindings = 0b11;
    const auto selects = [&](const uint32_t unit) {
        options.unit_bindings = unit;
        auto code = module_of(kTwoTextures);
        EXPECT_TRUE(shader::simplify_spirv(code, options));
        return count_ops(code)[spv::OpSelect];
    };
    EXPECT_EQ(selects(0b11), 0);
    EXPECT_EQ(selects(0b01), 0); // below 65520 a sum rounds back to the largest half
    EXPECT_EQ(selects(0), 2);
}

// Texels that only go into halves are read as halves. The other texture is read for a whole float too: it may hold raw words, which need every bit.
TEST(SpirvSimplify, TexelsOnlyForHalvesAreReadAsHalves) {
    auto code = module_of(kHalfReads);
    ASSERT_TRUE(shader::simplify_spirv(code));
    std::set<uint32_t> relaxed;
    std::vector<uint32_t> reads;
    for (size_t pc = 5; pc < code.size(); pc += code[pc] >> 16) {
        const uint32_t op = code[pc] & 0xFFFFu;
        if (op == spv::OpDecorate && code[pc + 2] == spv::DecorationRelaxedPrecision)
            relaxed.insert(code[pc + 1]);
        else if (op == spv::OpImageSampleImplicitLod)
            reads.push_back(code[pc + 2]);
    }
    ASSERT_EQ(reads.size(), 2);
    EXPECT_EQ(relaxed, (std::set<uint32_t>{ reads[0] })); // what nobody uses does not count
}

// v > most ? most : v is there for a NaN, which it lets through. Texels of plain textures are never one and neither is what is made of them: one
// clamp does it then, and the driver need not be told to keep NaNs. A texture of floats may hold a NaN: there everything stays.
TEST(SpirvSimplify, ANumberIsLimitedByOneInstruction) {
    shader::SimplifyOptions options;
    options.bounded_set = 3;
    options.bounded_bindings = 0b11;
    const auto look = [&](const uint32_t unit, bool &keeps_nan) {
        options.unit_bindings = unit;
        auto code = module_of(kLimits);
        EXPECT_TRUE(shader::simplify_spirv(code, options));
        uint32_t modes = 0, capabilities = 0;
        for (size_t pc = 5; pc < code.size(); pc += code[pc] >> 16) {
            modes += (code[pc] & 0xFFFFu) == spv::OpExecutionMode && code[pc + 2] == spv::ExecutionModeSignedZeroInfNanPreserve;
            capabilities += (code[pc] & 0xFFFFu) == spv::OpCapability && code[pc + 1] == spv::CapabilitySignedZeroInfNanPreserve;
        }
        EXPECT_EQ(modes, capabilities);
        keeps_nan = modes != 0;
        return count_ops(code);
    };
    bool keeps_nan = true;
    auto ops = look(0b11, keeps_nan);
    EXPECT_EQ(ops[spv::OpSelect], 0);
    EXPECT_EQ(ops[spv::OpFOrdGreaterThan] + ops[spv::OpFOrdLessThan], 0);
    EXPECT_EQ(ops[spv::OpExtInst], 1); // FClamp
    EXPECT_FALSE(keeps_nan);
    for (const uint32_t unit : { 0b01u, 0b10u, 0u }) { // one texture of floats is enough
        ops = look(unit, keeps_nan);
        EXPECT_EQ(ops[spv::OpSelect] > 0, true) << unit;
        EXPECT_EQ(ops[spv::OpExtInst], 0) << unit;
        EXPECT_TRUE(keeps_nan) << unit;
    }
}

// Of a NaN and a number the minimum and the maximum of the console are the number. A maximum with a constant is never a NaN, so it is one clamp with the
// upper limit; a minimum of something "between 0 and 1" and 2 can be 2.
TEST(SpirvSimplify, BesideANanTheOtherNumberComesOut) {
    const auto exts = [](const std::vector<uint32_t> &code) {
        std::map<uint32_t, int> found;
        for (size_t pc = 5; pc < code.size(); pc += code[pc] >> 16)
            if ((code[pc] & 0xFFFFu) == spv::OpExtInst)
                found[code[pc + 4]]++;
        return found;
    };
    constexpr uint32_t f_clamp = 43, n_min = 79, n_clamp = 81;
    auto code = module_of(kNanEnds);
    ASSERT_TRUE(shader::simplify_spirv(code));
    EXPECT_EQ(count_ops(code)[spv::OpSelect], 0);
    EXPECT_EQ(exts(code), (std::map<uint32_t, int>{ { n_clamp, 1 } }));

    code = module_of(kNanBeside);
    ASSERT_TRUE(shader::simplify_spirv(code));
    EXPECT_EQ(exts(code)[f_clamp], 1);
    EXPECT_EQ(exts(code)[n_min], 1);
    EXPECT_EQ(count_ops(code)[spv::OpSelect] + exts(code)[37], 1); // the limit after it stays, as one instruction or as two
}

// The square of a vector is never below 0 and one within one stays small, like 2 to the power of a small number: no saturation for them.
// The lane the programs fill up with 0 . 1 goes out of a square; in the product of two vectors it decides the sign of a zero and stays.
TEST(SpirvSimplify, ADotProductIsAsLargeAsItsVectors) {
    auto code = module_of(kLights);
    ASSERT_TRUE(shader::simplify_spirv(code));
    EXPECT_EQ(count_ops(code)[spv::OpSelect], 3); // the upper one of the square of any vector, both of the other product
    std::map<uint32_t, uint32_t> width, type_of;
    std::multiset<uint32_t> lanes;
    for (size_t pc = 5; pc < code.size(); pc += code[pc] >> 16) {
        const uint32_t op = code[pc] & 0xFFFFu;
        if (op == spv::OpTypeVector)
            width[code[pc + 1]] = code[pc + 3];
        else if (op == spv::OpLoad || op == spv::OpVectorShuffle || op == spv::OpCompositeConstruct || op == spv::OpExtInst)
            type_of[code[pc + 2]] = code[pc + 1];
        else if (op == spv::OpDot)
            lanes.insert(width[type_of[code[pc + 3]]]);
    }
    EXPECT_EQ(lanes, (std::multiset<uint32_t>{ 3, 3, 4 }));
}

// The attachment rounds an unblended colour as the program does: the pipeline chooses by a constant which of the two does it
TEST(SpirvSimplify, TheLastRoundingIsLeftToTheAttachment) {
    std::map<uint32_t, uint32_t> op_of, first, second; // id -> what makes it, the arms of a select
    const auto look = [&](const uint32_t constant) {
        shader::SimplifyOptions options;
        options.unit_inputs = 1u << 1;
        options.rounding_target_constant = constant;
        auto code = module_of(kRounded);
        EXPECT_TRUE(shader::simplify_spirv(code, options));
        op_of.clear(), first.clear(), second.clear();
        uint32_t stored = 0;
        for (size_t pc = 5; pc < code.size(); pc += code[pc] >> 16) {
            const uint32_t op = code[pc] & 0xFFFFu;
            if (op == spv::OpStore)
                stored = code[pc + 2];
            else if (op == spv::OpSelect)
                first[code[pc + 2]] = code[pc + 4], second[code[pc + 2]] = code[pc + 5];
            if (op == spv::OpSelect || op == spv::OpFDiv || op == spv::OpFMul || op == spv::OpExtInst)
                op_of[code[pc + 2]] = op;
        }
        return stored;
    };
    const uint32_t stored = look(3);
    ASSERT_EQ(op_of[stored], spv::OpSelect);
    EXPECT_EQ(op_of[first[stored]], spv::OpFMul); // the colour before the rounding, and before the limits of [0, 1]: the attachment has them too
    EXPECT_EQ(op_of[second[stored]], spv::OpFDiv); // the rounded one, for a blended draw
    // another constant, or none: the colour is what it was
    EXPECT_EQ(op_of[look(4)], spv::OpFDiv);
    EXPECT_EQ(op_of[look(~0u)], spv::OpFDiv);
}

// The program puts the colour of the screen into steps of a byte: an attachment of bytes holds nothing else. Where the attachment is another
// one the steps stay, without the way through a whole number. A value between 0 and 1 is not limited to that once more.
TEST(SpirvSimplify, TheOldColourOfAByteAttachmentIsTakenAsItIs) {
    const auto look = [&](const uint32_t constant, const bool relaxed) {
        auto code = module_of(kOldColour);
        std::map<uint32_t, uint32_t> op_of;
        std::map<uint32_t, std::vector<uint32_t>> uses; // the operands
        if (relaxed)
            for (size_t pc = 5, read = 0; pc < code.size(); pc += code[pc] >> 16) {
                if (!read)
                    for (size_t q = pc; q < code.size(); q += code[q] >> 16)
                        if ((code[q] & 0xFFFFu) == spv::OpImageRead)
                            read = code[q + 2];
                if ((code[pc] & 0xFFFFu) == spv::OpDecorate) {
                    const uint32_t words[] = { 3u << 16 | spv::OpDecorate, static_cast<uint32_t>(read), spv::DecorationRelaxedPrecision };
                    code.insert(code.begin() + pc, std::begin(words), std::end(words));
                    break;
                }
            }
        shader::SimplifyOptions options;
        options.rounding_target_constant = constant;
        shader::SimplifyStats stats;
        EXPECT_TRUE(shader::simplify_spirv(code, options, &stats)) << stats.refused;
        for (size_t pc = 5; pc < code.size(); pc += code[pc] >> 16)
            if (const uint32_t op = code[pc] & 0xFFFFu; op == spv::OpSelect || op == spv::OpFDiv || op == spv::OpFAdd || op == spv::OpImageRead) {
                op_of[code[pc + 2]] = op;
                uses[code[pc + 2]] = { code.begin() + pc + 3, code.begin() + pc + (code[pc] >> 16) };
            }
        auto ops = count_ops(code);
        EXPECT_EQ(ops[spv::OpConvertFToU], 0);
        EXPECT_EQ(ops[spv::OpConvertUToF], 0);
        EXPECT_EQ(ops[spv::OpFDiv], 2);
        EXPECT_EQ(ops[spv::OpExtInst], 7); // limit, round, without a sign; at least, at most, round, without a sign
        for (const auto &[id, op] : op_of)
            if (op == spv::OpFAdd) {
                const uint32_t from = uses[id][0];
                return op_of[from] == spv::OpSelect && op_of[uses[from][1]] == spv::OpImageRead && op_of[uses[from][2]] == spv::OpFDiv;
            }
        return false;
    };
    EXPECT_TRUE(look(3, false));
    EXPECT_FALSE(look(4, false)); // no such constant
    EXPECT_FALSE(look(3, true)); // read as a half it is only close to n / 255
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

// An array that is filled for every vertex and then read at a computed place costs the Mali driver twice the time, and memory for every vertex.
TEST(SpirvSimplify, ARowIsReadFromWhereItCameFrom) {
    auto code = module_of(kArray);
    shader::SimplifyOptions options;
    shader::SimplifyStats stats;
    ASSERT_TRUE(shader::simplify_spirv(code, options, &stats)) << stats.refused;
    EXPECT_EQ(stats.arrays_in_memory, 1u); // not asked for: the block is not laid out yet
    EXPECT_EQ(stores_to_private(code), 7);

    options.split_arrays = true;
    // also of a module that went through the pass already, as the recompiler does it
    for (auto start : { module_of(kArray), code }) {
        ASSERT_TRUE(shader::simplify_spirv(start, options, &stats)) << stats.refused;
        EXPECT_EQ(stats.arrays_in_memory, 0u);
        EXPECT_EQ(stores_to_private(start), 0);
        EXPECT_EQ(private_variables(start), 1); // the constants
        auto ops = count_ops(start);
        EXPECT_EQ(ops[spv::OpIEqual], 2); // the row that is worked out, once for each read
        EXPECT_EQ(ops[spv::OpULessThan], 2); // the part that is a copy
    }
}

TEST(SpirvSimplify, AnArrayWrittenAtAComputedPlaceStays) {
    auto code = module_of(kArrayWritten);
    shader::SimplifyOptions options;
    options.split_arrays = true;
    shader::SimplifyStats stats;
    ASSERT_TRUE(shader::simplify_spirv(code, options, &stats)) << stats.refused;
    EXPECT_EQ(stats.arrays_in_memory, 1u);
    EXPECT_EQ(stores_to_private(code), 8);
}

// Half of the shaders of the games put a colour into bytes and took it out right after: nine operations for every pixel that did nothing.
TEST(SpirvSimplify, AByteIsTakenFromWhereItWasMade) {
    auto code = module_of(kBytes);
    shader::SimplifyStats stats;
    ASSERT_TRUE(shader::simplify_spirv(code, {}, &stats)) << stats.refused;
    auto ops = count_ops(code);
    EXPECT_EQ(ops[spv::OpBitFieldInsert], 0);
    EXPECT_EQ(ops[spv::OpBitwiseAnd], 0);
    EXPECT_EQ(ops[spv::OpShiftRightLogical], 0);
    EXPECT_EQ(ops[spv::OpBitFieldUExtract], 1); // out of the word that is wider than its field, straight from it
    EXPECT_EQ(ops[spv::OpExtInst], 2); // the clamp and the rounding stay: they are what a byte does to a colour
}

// A third of the shaders of the games: the old pixel was read from the screen, multiplied with 0 and added.
TEST(SpirvSimplify, ABlendingThatIsOffLeavesTheColour) {
    auto code = module_of(kBlend);
    shader::SimplifyStats stats;
    ASSERT_TRUE(shader::simplify_spirv(code, {}, &stats)) << stats.refused;
    auto ops = count_ops(code);
    EXPECT_EQ(ops[spv::OpFSub], 0);
    EXPECT_EQ(ops[spv::OpFAdd], 0);
    EXPECT_EQ(ops[spv::OpBitFieldUExtract], 1); // the old pixel is not looked at any more, the number of 16 bits is
    EXPECT_EQ(ops[spv::OpExtInst], 6); // the colour once, the number that does not fit into a byte: limit, round, without a sign
    EXPECT_EQ(ops[spv::OpConvertFToU], 0); // a rounded number is not made whole and a float again
    // times 255 twice, the unknown number times 0, times 3/4
    EXPECT_EQ(lanes_of_products(code), 4);
}

// The shaders that move the bones of a figure worked out every address with ten checks, though an index of 16 bits can not get that far.
TEST(SpirvSimplify, ANarrowIndexNeedsNoChecks) {
    auto code = module_of(kPlace);
    shader::SimplifyStats stats;
    ASSERT_TRUE(shader::simplify_spirv(code, {}, &stats)) << stats.refused;
    auto ops = count_ops(code);
    EXPECT_EQ(ops[spv::OpBitFieldInsert], 0);
    EXPECT_EQ(ops[spv::OpBitFieldSExtract], 0);
    // those of the other index, which can be any number, stay
    EXPECT_EQ(ops[spv::OpSGreaterThan], 2);
    EXPECT_EQ(ops[spv::OpSelect], 2);
    EXPECT_EQ(ops[spv::OpShiftRightLogical], 1);
    EXPECT_EQ(ops[spv::OpISub], 1);
    EXPECT_EQ(ops[spv::OpIMul], 2);
    EXPECT_EQ(ops[spv::OpIAdd], 3); // 60 and 4 are one sum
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
