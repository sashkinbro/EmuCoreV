// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

// make_fetch_slope (shader/fetch_blend.h): programs that lay something over a half float surface by hand, given to the blend unit.
// The modules are data/fetch_slope/*.spvasm. A small interpreter runs a program as it is and its variant with two sources; what the
// blend unit makes of the two must be what the program meant.

#include <gtest/gtest.h>

#include <SPIRV/GLSL.std.450.h>
#include <SPIRV/spirv.hpp>

#include <shader/fetch_blend.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <iterator>
#include <map>
#include <random>
#include <stdexcept>
#include <vector>

#include "fetch_add_modules.inc"
#include "fetch_slope_modules.inc"

namespace {

using Vec = std::array<float, 4>;

struct Colours {
    Vec first{}, second{};
    bool reads = false; // the colour attachment
};

// The programs of the modules: one function, floats up to four channels (halves are kept as floats), no loops
class Interpreter {
public:
    explicit Interpreter(const std::vector<uint32_t> &words)
        : in(words) {
        for (size_t pc = 5; pc < in.size(); pc += in[pc] >> 16) {
            const uint32_t *w = &in[pc];
            const auto op = static_cast<spv::Op>(w[0] & 0xFFFFu);
            if (op == spv::OpDecorate && w[2] == spv::DecorationLocation)
                location[w[1]] = w[3];
            if (op == spv::OpDecorate && w[2] == spv::DecorationIndex)
                index[w[1]] = w[3];
            if (op == spv::OpLabel)
                labels[w[1]] = pc;
            if (op == spv::OpFunction && !body)
                body = pc;
            if (op >= spv::OpTypeVoid && op <= spv::OpTypeFunction)
                types[w[1]] = pc;
        }
    }

    Colours run(const Vec &input, const Vec &colour) {
        Colours out;
        std::map<uint32_t, Vec> value;
        std::map<uint32_t, uint32_t> storage;
        uint32_t block = 0, before = 0;
        for (size_t pc = 5; pc < in.size();) {
            const uint32_t *w = &in[pc];
            const uint32_t n = w[0] >> 16;
            const auto op = static_cast<spv::Op>(w[0] & 0xFFFFu);
            pc += n;
            const auto a = [&](const uint32_t i) { return value.at(w[i]); };
            const auto each = [&](auto f) {
                Vec r{};
                for (int c = 0; c < 4; c++)
                    r[c] = f(c);
                value[w[2]] = r;
            };
            switch (op) {
            case spv::OpConstant: value[w[2]] = Vec{ number(w[1], w[3]) }; break;
            case spv::OpConstantNull: value[w[2]] = Vec{}; break;
            case spv::OpConstantComposite:
            case spv::OpCompositeConstruct: {
                Vec r{};
                uint32_t to = 0;
                for (uint32_t i = 3; i < n; i++)
                    for (uint32_t c = 0; c < width_of(w[i]); c++)
                        r.at(to++) = a(i)[c];
                value[w[2]] = r;
                break;
            }
            case spv::OpVariable: storage[w[2]] = w[3]; break;
            case spv::OpLoad:
                if (storage.at(w[3]) == spv::StorageClassInput)
                    value[w[2]] = input;
                break;
            case spv::OpImageRead:
                value[w[2]] = colour;
                out.reads = true;
                break;
            case spv::OpStore:
                if (location.at(w[1]) == 0)
                    (index.count(w[1]) && index[w[1]] == 1 ? out.second : out.first) = a(2);
                break;
            case spv::OpCopyObject:
            case spv::OpFConvert: value[w[2]] = a(3); break;
            case spv::OpFNegate: each([&](int c) { return -a(3)[c]; }); break;
            case spv::OpFAdd: each([&](int c) { return a(3)[c] + a(4)[c]; }); break;
            case spv::OpFSub: each([&](int c) { return a(3)[c] - a(4)[c]; }); break;
            case spv::OpFMul: each([&](int c) { return a(3)[c] * a(4)[c]; }); break;
            case spv::OpFDiv: each([&](int c) { return a(3)[c] / a(4)[c]; }); break;
            case spv::OpVectorTimesScalar: each([&](int c) { return a(3)[c] * a(4)[0]; }); break;
            case spv::OpFOrdLessThan: each([&](int c) { return a(3)[c] < a(4)[c] ? 1.0f : 0.0f; }); break;
            case spv::OpFOrdGreaterThan: each([&](int c) { return a(3)[c] > a(4)[c] ? 1.0f : 0.0f; }); break;
            case spv::OpSelect: each([&](int c) { return a(3)[width_of(w[3]) == 1 ? 0 : c] != 0.0f ? a(4)[c] : a(5)[c]; }); break;
            case spv::OpCompositeExtract: value[w[2]] = Vec{ a(3)[w[4]] }; break;
            case spv::OpCompositeInsert: {
                Vec r = a(4);
                r[w[5]] = a(3)[0];
                value[w[2]] = r;
                break;
            }
            case spv::OpVectorShuffle: {
                const uint32_t left = width_of(w[3]);
                each([&](int c) { return 5u + c >= n ? 0.0f : w[5 + c] < left ? a(3)[w[5 + c]] : a(4)[w[5 + c] - left]; });
                break;
            }
            case spv::OpPhi:
                for (uint32_t i = 3; i + 1 < n; i += 2)
                    if (w[i + 1] == before)
                        value[w[2]] = a(i);
                break;
            case spv::OpExtInst:
                switch (w[4]) {
                case GLSLstd450Fma: each([&](int c) { return a(5)[c] * a(6)[c] + a(7)[c]; }); break;
                case GLSLstd450FMix: each([&](int c) { return a(5)[c] * (1.0f - a(7)[c]) + a(6)[c] * a(7)[c]; }); break;
                case GLSLstd450FMin: each([&](int c) { return std::min(a(5)[c], a(6)[c]); }); break;
                case GLSLstd450FMax: each([&](int c) { return std::max(a(5)[c], a(6)[c]); }); break;
                case GLSLstd450FClamp: each([&](int c) { return std::min(std::max(a(5)[c], a(6)[c]), a(7)[c]); }); break;
                default: throw std::runtime_error("extended instruction");
                }
                break;
            case spv::OpLabel:
                before = block;
                block = w[1];
                break;
            case spv::OpBranch: pc = labels.at(w[1]); break;
            case spv::OpBranchConditional: pc = labels.at(a(1)[0] != 0.0f ? w[2] : w[3]); break;
            case spv::OpReturn: return out;
            default:
                if (pc > body && op != spv::OpFunction && op != spv::OpSelectionMerge)
                    throw std::runtime_error("instruction " + std::to_string(op));
                break;
            }
            bool has_result = false, has_type = false;
            result_and_type(op, has_result, has_type);
            if (has_result && has_type)
                type_of[w[2]] = w[1];
        }
        throw std::runtime_error("no end");
    }

private:
    const std::vector<uint32_t> &in;
    std::map<uint32_t, uint32_t> location, index, type_of;
    std::map<uint32_t, size_t> labels, types;
    size_t body = 0;

    static void result_and_type(const spv::Op op, bool &has_result, bool &has_type) {
        has_result = has_type = op != spv::OpStore && op != spv::OpBranch && op != spv::OpBranchConditional && op != spv::OpLabel && op != spv::OpSelectionMerge
            && op != spv::OpDecorate && op != spv::OpEntryPoint && op != spv::OpExecutionMode && op != spv::OpExtInstImport && op != spv::OpMemoryModel
            && op != spv::OpCapability && !(op >= spv::OpTypeVoid && op <= spv::OpTypeFunction);
    }
    uint32_t width_of(const uint32_t id) const {
        const size_t type = types.at(type_of.at(id));
        return (in[type] & 0xFFFFu) == spv::OpTypeVector ? in[type + 3] : 1;
    }
    float number(const uint32_t type, const uint32_t word) const {
        const size_t t = types.at(type);
        if ((in[t] & 0xFFFFu) != spv::OpTypeFloat)
            return static_cast<float>(word);
        if (in[t + 2] == 32)
            return std::bit_cast<float>(word);
        const float value = std::ldexp(static_cast<float>((word & 0x3FFu) | 0x400u), static_cast<int>((word >> 10) & 0x1F) - 25);
        return word & 0x8000u ? -value : value;
    }
};

template <size_t N>
std::vector<uint32_t> module_of(const uint32_t (&words)[N]) {
    return { words, words + N };
}

template <size_t N>
bool refused(const uint32_t (&words)[N], const uint32_t write_mask = 0xF) {
    std::vector<uint32_t> variant = module_of(words);
    return !shader::make_fetch_slope(variant, write_mask) && variant == module_of(words);
}

// the program and its variant over random light and colours, the ones of a bright scene too
template <size_t N>
void expect_the_same_picture(const uint32_t (&words)[N]) {
    const std::vector<uint32_t> program = module_of(words);
    std::vector<uint32_t> variant = program;
    ASSERT_TRUE(shader::make_fetch_slope(variant));
    std::mt19937 random(7);
    for (int round = 0; round < 2000; round++) {
        const float scale = round % 3 == 0 ? 1.0f : round % 3 == 1 ? 60.0f : 240.0f; // (a product still is a half)
        std::uniform_real_distribution<float> light(0.01f, scale), alpha(0.0f, 1.0f);
        const Vec input{ light(random), light(random), light(random), alpha(random) };
        const Vec colour{ light(random), light(random), light(random), alpha(random) };
        const Colours meant = Interpreter(program).run(input, colour);
        const Colours drawn = Interpreter(variant).run(input, colour);
        ASSERT_TRUE(meant.reads);
        ASSERT_FALSE(drawn.reads);
        for (int c = 0; c < 4; c++) {
            const float blended = drawn.first[c] + colour[c] * drawn.second[c];
            const float size = std::max({ 1.0f, std::fabs(meant.first[c]), std::fabs(drawn.first[c]), std::fabs(colour[c] * drawn.second[c]) });
            ASSERT_NEAR(blended, meant.first[c], size * 1e-5f) << "channel " << c << " round " << round;
        }
    }
}

} // namespace

// Uncharted's smoke: 137 draws with a barrier between them for three, 10 ms on an Adreno 610
TEST(FetchSlope, SmokeOverABrightSceneIsBlended) {
    expect_the_same_picture(kSlopeSmoke);
}

// a colour of 900 under a light of 900: the difference of the two results would leave little of a factor of 0.01
TEST(FetchSlope, TheFactorDoesNotDependOnTheLight) {
    std::vector<uint32_t> variant = module_of(kSlopeSmoke);
    ASSERT_TRUE(shader::make_fetch_slope(variant));
    for (const float light : { 0.0f, 1.0f, 900.0f, 60000.0f }) {
        const Colours drawn = Interpreter(variant).run({ light, light, light, 0.75f }, {});
        EXPECT_EQ(drawn.second, (Vec{ 0.25f, 0.25f, 0.25f, 1.0f })) << light;
        EXPECT_EQ(drawn.first, (Vec{ light * 0.75f, light * 0.75f, light * 0.75f, 0.0f })) << light;
    }
}

TEST(FetchSlope, EveryStepHasItsSlope) {
    expect_the_same_picture(kSlopeFog);
    expect_the_same_picture(kSlopeQuotient);
    expect_the_same_picture(kSlopeLimits);
    expect_the_same_picture(kSlopeChosen);
    expect_the_same_picture(kSlopeJoined);
    expect_the_same_picture(kSlopeFmaOfColour);
}

// the simpler shapes of fetch_add.h are blends as well
TEST(FetchSlope, SumsAndProductsAreBlendsToo) {
    expect_the_same_picture(kAddLight);
    expect_the_same_picture(kAddAlphaKept);
    expect_the_same_picture(kAddAlphaOwn);
    expect_the_same_picture(kAddChannelByChannel);
    expect_the_same_picture(kAddScaled);
    expect_the_same_picture(kAddSubtracted);
    expect_the_same_picture(kAddTwice);
}

TEST(FetchSlope, WhatIsNoBlendIsLeftAlone) {
    EXPECT_TRUE(refused(kSlopeSquared));
    EXPECT_TRUE(refused(kSlopeFmaSquared));
    EXPECT_TRUE(refused(kSlopeMixedByColour));
    EXPECT_TRUE(refused(kSlopeDividedByColour));
    EXPECT_TRUE(refused(kSlopeTwoChannels));
    EXPECT_TRUE(refused(kSlopeLimitedAtOne));
    EXPECT_TRUE(refused(kSlopeLimitedUpsideDown));
    EXPECT_TRUE(refused(kSlopeChosenByColour));
    EXPECT_TRUE(refused(kSlopeSquareRoot));
    EXPECT_TRUE(refused(kSlopeLooksUpWithIt));
    EXPECT_TRUE(refused(kAddSaturatedAtOne));
    EXPECT_TRUE(refused(kAddBranch));
    EXPECT_TRUE(refused(kAddLeaks));
    EXPECT_TRUE(refused(kAddReadBack));
    EXPECT_TRUE(refused(kAddNotWritten));
}

TEST(FetchSlope, OnlyWrittenChannelsHaveToFit) {
    EXPECT_TRUE(refused(kAddSwapped)); // red and green change places
    EXPECT_FALSE(refused(kAddSwapped, 0xC));
}
