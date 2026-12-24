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

// shader/fetch_lift.h: which fetching programs may be drawn as a dst * F blend, and F.
// The modules (data/fetch_lift/*.spvasm) read dst from a subpass input and k from member 1 (offset 16) of the uniform block at set 0
// binding 1, and a varying from Input location 0.

#include <gtest/gtest.h>

#include <shader/fetch_blend.h>
#include <shader/fetch_lift.h>

#include <algorithm>
#include <cstring>
#include <iterator>
#include <memory>
#include <vector>

#include "fetch_lift_modules.inc"

using shader::FetchLiftIo;
using shader::FetchLiftModule;
using shader::FetchLiftResult;
using shader::FetchLiftStatus;

namespace {

template <size_t N>
std::unique_ptr<FetchLiftModule> parse(const uint32_t (&words)[N]) {
    return FetchLiftModule::parse(words, N);
}

FetchLiftResult run(FetchLiftModule &module, const float k[4], uint32_t write_mask = 0xF, uint32_t unit_inputs = 0) {
    float block[8] = {};
    std::memcpy(block + 4, k, sizeof(float) * 4);
    FetchLiftIo io;
    io.unit_inputs = unit_inputs;
    io.read_block = [&](uint32_t set, uint32_t binding, uint32_t offset, uint32_t size, void *out) {
        if (set != 0 || binding != 1 || offset + size > sizeof(block))
            return false;
        std::memcpy(out, reinterpret_cast<const uint8_t *>(block) + offset, size);
        return true;
    };
    return module.evaluate(io, write_mask);
}

} // namespace

TEST(FetchLift, ScaleThroughHalfPackingLifts) {
    auto module = parse(kLiftPacked);
    ASSERT_TRUE(module);
    const float k[4] = { 0.5f, 0.25f, 1.0f, 0.75f };
    const FetchLiftResult r = run(*module, k);
    ASSERT_EQ(r.status, FetchLiftStatus::Lift);
    for (int c = 0; c < 4; c++)
        EXPECT_FLOAT_EQ(r.factor[c], k[c]);
    // the same module, other data: evaluated again
    const float k2[4] = { 0.125f, 0.0f, 0.5f, 1.0f };
    const FetchLiftResult r2 = run(*module, k2);
    ASSERT_EQ(r2.status, FetchLiftStatus::Lift);
    for (int c = 0; c < 4; c++)
        EXPECT_FLOAT_EQ(r2.factor[c], k2[c]);
}

TEST(FetchLift, ProductClampedOverDstRangeKeepsTheScale) {
    // clamp(dst * k, 0, 1) is dst * k for k in [0, 1]: the output is dst * k * k
    auto module = parse(kClampThenScale);
    ASSERT_TRUE(module);
    const float k[4] = { 0.5f, 0.25f, 1.0f, 0.75f };
    const FetchLiftResult r = run(*module, k);
    ASSERT_EQ(r.status, FetchLiftStatus::Lift);
    for (int c = 0; c < 4; c++)
        EXPECT_FLOAT_EQ(r.factor[c], k[c] * k[c]);
    // k > 1: the clamp cuts dst * k for some dst, which a blend factor cannot express
    const float big[4] = { 2.0f, 0.25f, 1.0f, 0.75f };
    EXPECT_NE(run(*module, big).status, FetchLiftStatus::Lift);
}

TEST(FetchLift, VaryingAddedToTheScaledColourRefuses) {
    auto module = parse(kPlusVarying);
    ASSERT_TRUE(module);
    const float k[4] = { 0.5f, 0.5f, 0.5f, 0.5f };
    EXPECT_EQ(run(*module, k).status, FetchLiftStatus::Refused);
}

TEST(FetchLift, BranchOnTheFetchedColourRefuses) {
    auto module = parse(kBranchOnDst);
    ASSERT_TRUE(module);
    const float k[4] = { 0.5f, 0.5f, 0.5f, 0.5f };
    EXPECT_EQ(run(*module, k).status, FetchLiftStatus::Refused);
}

TEST(FetchLift, SwizzledChannelRefuses) {
    // out.r = dst.g * k: a blend scales every channel by its own dst channel only
    auto module = parse(kSwizzled);
    ASSERT_TRUE(module);
    const float k[4] = { 0.5f, 0.5f, 0.5f, 0.5f };
    EXPECT_EQ(run(*module, k).status, FetchLiftStatus::Refused);
    // with red and green masked out the remaining channels are dst_c * k
    EXPECT_EQ(run(*module, k, 0xC).status, FetchLiftStatus::Lift);
}

TEST(FetchLift, BranchOnUniformDataDecidesPerDraw) {
    auto module = parse(kUniformBranch);
    ASSERT_TRUE(module);
    const float lift[4] = { 0.25f, 0.5f, 0.5f, 0.5f };
    const FetchLiftResult r = run(*module, lift);
    ASSERT_EQ(r.status, FetchLiftStatus::Lift);
    EXPECT_FLOAT_EQ(r.factor[0], 0.25f);
    // the other branch multiplies by a varying: refused for this draw only
    const float other[4] = { 0.75f, 0.5f, 0.5f, 0.5f };
    EXPECT_EQ(run(*module, other).status, FetchLiftStatus::RefusedForDraw);
    EXPECT_EQ(run(*module, lift).status, FetchLiftStatus::Lift);
}

TEST(FetchLift, MissingDrawDataRefusesForTheDraw) {
    auto module = parse(kLiftPacked);
    ASSERT_TRUE(module);
    FetchLiftIo io; // nothing can be read
    EXPECT_NE(module->evaluate(io, 0xF).status, FetchLiftStatus::Lift);
}

TEST(FetchLift, EveryEvaluationStartsClean) {
    // a module is evaluated for every draw: refused and lifted draws in any order must not change each other's result
    auto module = parse(kClampThenScale);
    ASSERT_TRUE(module);
    for (int i = 0; i < 2000; i++) {
        const float k[4] = { 0.5f, 0.25f, 1.0f, 0.75f };
        if (i % 3 == 1) {
            FetchLiftIo no_data;
            ASSERT_NE(module->evaluate(no_data, 0xF).status, FetchLiftStatus::Lift);
            continue;
        }
        const FetchLiftResult r = run(*module, k);
        ASSERT_EQ(r.status, FetchLiftStatus::Lift) << i;
        for (int c = 0; c < 4; c++)
            ASSERT_FLOAT_EQ(r.factor[c], k[c] * k[c]) << i;
    }
}

// o = dst * (1 - v.a) + v * k * v.a with v a vertex colour, in [0, 1]
TEST(FetchLift, BlendByAVaryingFactorIsFoundWhereItsBoundsAllowIt) {
    auto module = parse(kBlendByVarying);
    ASSERT_TRUE(module);
    constexpr uint32_t colour_at_1 = 1u << 1;
    const float k[4] = { 0.5f, 2.0f, 0.0f, 1.0f };
    EXPECT_EQ(run(*module, k, 0xF, colour_at_1).status, FetchLiftStatus::Blend);
    EXPECT_TRUE(module->can_blend());
    // a colour below 0 is clamped by the blend unit, not by the program: another picture
    const float negative[4] = { 0.5f, -0.5f, 0.0f, 1.0f };
    EXPECT_EQ(run(*module, negative, 0xF, colour_at_1).status, FetchLiftStatus::RefusedForDraw);
    EXPECT_EQ(run(*module, negative, 0xD, colour_at_1).status, FetchLiftStatus::Blend); // green is not written
    EXPECT_EQ(run(*module, k, 0xF, colour_at_1).status, FetchLiftStatus::Blend);
}

TEST(FetchLift, BlendByAnUnboundedFactorRefuses) {
    auto module = parse(kBlendByVarying);
    ASSERT_TRUE(module);
    const float k[4] = { 0.5f, 0.5f, 0.5f, 1.0f };
    const FetchLiftStatus status = run(*module, k).status;
    EXPECT_TRUE(status == FetchLiftStatus::Refused || status == FetchLiftStatus::RefusedForDraw);
}

namespace {

struct Seen {
    int input_attachments = 0, reads = 0, second_sources = 0, stores = 0, interfaces = 0, kills = 0;
};

Seen look(const std::vector<uint32_t> &words) {
    Seen seen;
    for (size_t pc = 5; pc < words.size() && words[pc] >> 16; pc += words[pc] >> 16) {
        const uint32_t *w = &words[pc];
        const uint32_t n = w[0] >> 16;
        switch (w[0] & 0xFFFFu) {
        case 15: seen.interfaces = static_cast<int>(n) - 5; break; // OpEntryPoint, "main" takes two words
        case 62: seen.stores++; break;
        case 71:
            seen.input_attachments += w[2] == 43; // InputAttachmentIndex
            seen.second_sources += w[2] == 32 && w[3] == 1; // Index
            break;
        case 98: seen.reads++; break;
        case 252: seen.kills++; break;
        default: break;
        }
    }
    return seen;
}

template <size_t N>
bool blend_variant(const uint32_t (&words)[N], std::vector<uint32_t> &out) {
    out.assign(words, words + N);
    return shader::make_fetch_blend(out);
}

} // namespace

TEST(FetchBlend, TheVariantHasTwoSourcesAndNoInputAttachment) {
    std::vector<uint32_t> words;
    ASSERT_TRUE(blend_variant(kBlendByVarying, words));
    const Seen seen = look(words);
    EXPECT_EQ(seen.input_attachments, 0);
    EXPECT_EQ(seen.reads, 0);
    EXPECT_EQ(seen.second_sources, 1);
    EXPECT_EQ(seen.stores, 2);
    EXPECT_EQ(seen.interfaces, 3); // the varying and both outputs
    EXPECT_EQ(seen.kills, 1); // what does not depend on the colour is there once
}

TEST(FetchBlend, ABranchOnTheColourCannotBeDoubled) {
    std::vector<uint32_t> words;
    EXPECT_FALSE(blend_variant(kBranchOnDst, words));
    EXPECT_TRUE(std::equal(words.begin(), words.end(), std::begin(kBranchOnDst), std::end(kBranchOnDst)));
    std::vector<uint32_t> junk = { 0x07230203u, 0x00010000u, 0, 16, 0, 0xFFFFFFFFu, 1, 2 };
    EXPECT_FALSE(shader::make_fetch_blend(junk));
}

TEST(FetchLift, GarbageIsNotParsed) {
    const uint32_t junk[8] = { 0x07230203u, 0x00010000u, 0, 16, 0, 0xFFFFFFFFu, 1, 2 };
    EXPECT_FALSE(FetchLiftModule::parse(junk, 8));
    EXPECT_FALSE(FetchLiftModule::parse(junk, 3));
}
