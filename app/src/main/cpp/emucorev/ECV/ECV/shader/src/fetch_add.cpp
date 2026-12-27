// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

#include <SPIRV/GLSL.std.450.h>
#define SPV_ENABLE_UTILITY_CODE
#include <SPIRV/spirv.hpp>

#include <shader/fetch_add.h>

#include <array>
#include <bit>
#include <cmath>
#include <vector>

namespace shader {

namespace {

constexpr float largest_half = 65504.0f;

// What a channel of a value is made of
enum class Kind : uint8_t {
    Free, // nothing of the fetched colour
    Sum, // channel `of` of the fetched colour + something free
    AtLimit, // the answer of "is this Sum beyond the largest half", good for choosing the largest half instead
};

struct Lane {
    Kind kind = Kind::Free;
    uint8_t of = 0;
    bool operator==(const Lane &) const = default;
};

using Lanes = std::array<Lane, 4>;

class Follower {
public:
    Follower(const uint32_t *words, const size_t count)
        : in(words)
        , count(count) {}

    bool run(uint32_t write_mask);

private:
    const uint32_t *in;
    size_t count;
    struct Id {
        uint32_t at = 0; // its definition
        bool any = false; // some lane is not free
        Lanes lanes{};
    };
    std::vector<Id> ids;
    uint32_t glsl = 0;

    spv::Op op_of(const uint32_t id) const { return ids[id].at ? static_cast<spv::Op>(in[ids[id].at] & 0xFFFFu) : spv::OpNop; }
    uint32_t length(const size_t pc) const { return in[pc] >> 16; }
    // channels of a type, 0: something else than a number or a vector of up to four
    uint32_t width(const uint32_t type) const {
        switch (op_of(type)) {
        case spv::OpTypeFloat:
        case spv::OpTypeInt:
        case spv::OpTypeBool: return 1;
        case spv::OpTypeVector: return in[ids[type].at + 3] <= 4 ? in[ids[type].at + 3] : 0;
        default: return 0;
        }
    }
    uint32_t type_of(const uint32_t id) const {
        switch (op_of(id)) {
        case spv::OpNop:
        case spv::OpLabel: return 0;
        default: return in[ids[id].at + 1];
        }
    }
    bool is_scalar_float(const uint32_t type, uint32_t &bits) const {
        const uint32_t scalar = op_of(type) == spv::OpTypeVector ? in[ids[type].at + 2] : type;
        if (op_of(scalar) != spv::OpTypeFloat)
            return false;
        bits = in[ids[scalar].at + 2];
        return true;
    }
    bool constant(uint32_t id, uint32_t lane, float &value) const;
    // every channel of a constant is `value` / is at least the largest half in magnitude, with the sign
    bool is_one(uint32_t id, uint32_t lane) const {
        float value;
        return constant(id, lane, value) && value == 1.0f;
    }
    bool is_limit(uint32_t id, uint32_t lane) const {
        float value;
        return constant(id, lane, value) && std::fabs(value) >= largest_half;
    }
    // an operand of an operation channel by channel; a scalar counts for every channel
    Lane lane(const uint32_t id, const uint32_t c) const { return ids[id].lanes[c]; }
    bool any(const uint32_t id) const { return ids[id].any; }
};

bool Follower::constant(const uint32_t id, const uint32_t lane, float &value) const {
    const spv::Op op = op_of(id);
    if (op == spv::OpConstantComposite) {
        const uint32_t at = ids[id].at;
        return lane + 3 < length(at) && constant(in[at + 3 + lane], 0, value);
    }
    if (op == spv::OpConstantNull) {
        value = 0.0f;
        return true;
    }
    uint32_t bits = 0;
    if (op != spv::OpConstant || !is_scalar_float(type_of(id), bits))
        return false;
    const uint32_t word = in[ids[id].at + 3];
    if (bits == 32) {
        value = std::bit_cast<float>(word);
        return true;
    }
    if (bits != 16)
        return false;
    const uint32_t exponent = (word >> 10) & 0x1Fu, mantissa = word & 0x3FFu;
    value = exponent == 0x1Fu ? (mantissa ? NAN : INFINITY)
        : exponent            ? std::ldexp(static_cast<float>(mantissa | 0x400u), static_cast<int>(exponent) - 25)
                              : std::ldexp(static_cast<float>(mantissa), -24);
    if (word & 0x8000u)
        value = -value;
    return true;
}

bool Follower::run(const uint32_t write_mask) {
    if (count < 5 || in[0] != spv::MagicNumber || in[3] == 0 || in[3] > (1u << 20) || !(write_mask & 0xFu))
        return false;
    ids.resize(in[3]);
    const uint32_t bound = in[3];
    std::vector<bool> is_location_0(bound), is_index_1(bound);
    uint32_t colour = 0, functions = 0;
    bool fetched = false, stored = false;

    for (size_t pc = 5; pc < count;) {
        const uint32_t *w = &in[pc];
        const uint32_t n = w[0] >> 16;
        const spv::Op op = static_cast<spv::Op>(w[0] & 0xFFFFu);
        if (n == 0 || n > count - pc)
            return false;
        bool has_result = false, has_type = false;
        spv::HasResultAndType(op, &has_result, &has_type);
        const uint32_t result = has_result && n > (has_type ? 2u : 1u) ? w[has_type ? 2 : 1] : 0;
        if (has_result && (result == 0 || result >= bound || (has_type && w[1] >= bound)))
            return false;
        if (result)
            ids[result].at = static_cast<uint32_t>(pc);
        pc += n;
        const uint32_t channels = result && has_type ? width(w[1]) : 0;
        const auto known = [&](const uint32_t id) { return id < bound && ids[id].at != 0; };
        // the operands that are ids, for everything that is not looked at closely: one that carries the colour is the end
        const auto touches_colour = [&](const uint32_t first) {
            for (uint32_t i = first; i < n; i++) {
                if (w[i] < bound && any(w[i]))
                    return true; // (a literal can look like an id: then the program is refused, which is safe)
            }
            return false;
        };
        const auto keep = [&](const Lanes &lanes) {
            Id &id = ids[result];
            id.lanes = lanes;
            for (uint32_t c = 0; c < channels; c++)
                id.any |= lanes[c].kind != Kind::Free;
        };

        switch (op) {
        case spv::OpExtInstImport:
            if (!glsl)
                glsl = w[1];
            continue;
        case spv::OpDecorate:
            if (n >= 4 && w[1] < bound && w[2] == spv::DecorationLocation && w[3] == 0)
                is_location_0[w[1]] = true;
            if (n >= 4 && w[1] < bound && w[2] == spv::DecorationIndex && w[3] == 1)
                is_index_1[w[1]] = true;
            continue;
        case spv::OpName:
        case spv::OpMemberName:
        case spv::OpString:
        case spv::OpSource:
        case spv::OpSourceExtension:
        case spv::OpExtension:
        case spv::OpLine:
        case spv::OpEntryPoint:
        case spv::OpExecutionMode:
        case spv::OpMemberDecorate:
            continue;
        case spv::OpVariable:
            if (w[3] == spv::StorageClassOutput && is_location_0[result] && !is_index_1[result]) {
                if (colour)
                    return false;
                colour = result;
            }
            continue;
        case spv::OpFunction:
            // the simplified program is one function
            if (++functions != 1)
                return false;
            continue;
        case spv::OpFunctionCall:
        case spv::OpCopyMemory:
        case spv::OpCopyMemorySized:
            return false;
        case spv::OpLoad:
        case spv::OpAccessChain:
        case spv::OpInBoundsAccessChain:
        case spv::OpPtrAccessChain:
            // the colour that was written, or a part of it by itself
            if (n < 4 || (colour && w[3] == colour))
                return false;
            break;
        case spv::OpImageRead: {
            // the fetch: the only read of an image that has no format and lies in the pass itself
            if (n < 5 || !known(w[3]))
                return false;
            const uint32_t image = type_of(w[3]);
            if (op_of(image) != spv::OpTypeImage)
                return false;
            if (in[ids[image].at + 3] != spv::DimSubpassData) {
                if (touches_colour(3))
                    return false;
                continue;
            }
            uint32_t bits = 0;
            if (channels != 4 || n != 5 || !is_scalar_float(w[1], bits))
                return false;
            Lanes lanes;
            for (uint8_t c = 0; c < 4; c++)
                lanes[c] = { Kind::Sum, c };
            keep(lanes);
            fetched = true;
            continue;
        }
        case spv::OpStore: {
            if (n < 3 || !known(w[1]) || !known(w[2]))
                return false;
            if (w[1] == colour) {
                const uint32_t stored_channels = width(type_of(w[2]));
                for (uint32_t c = 0; c < 4; c++) {
                    if ((write_mask & (1u << c)) && (c >= stored_channels || lane(w[2], c) != Lane{ Kind::Sum, static_cast<uint8_t>(c) }))
                        return false;
                }
                stored = true;
                continue;
            }
            if (any(w[1]) || any(w[2]))
                return false;
            continue;
        }
        default:
            break;
        }

        // Everything below works on values; one that nothing of the colour goes into is free
        if (op == spv::OpPhi) {
            Lanes lanes;
            bool carries = false, unknown = false;
            for (uint32_t i = 3; i + 1 < n; i += 2) {
                if (!known(w[i]))
                    unknown = true; // comes from further down, a loop
                else
                    carries |= any(w[i]);
            }
            if (!carries && !unknown)
                continue;
            if (unknown || channels == 0)
                return false;
            for (uint32_t c = 0; c < channels; c++) {
                lanes[c] = lane(w[3], c);
                for (uint32_t i = 5; i + 1 < n; i += 2) {
                    if (lane(w[i], c) != lanes[c])
                        return false;
                }
                if (lanes[c].kind == Kind::AtLimit)
                    return false;
            }
            keep(lanes);
            continue;
        }
        const uint32_t first = op == spv::OpExtInst ? 5 : has_type ? 3 : has_result ? 2 : 1;
        if (!touches_colour(first))
            continue;
        if (channels == 0)
            return false; // a branch, a store elsewhere, ...

        Lanes lanes;
        switch (op) {
        case spv::OpCopyObject:
            lanes = ids[w[3]].lanes;
            break;
        case spv::OpFConvert: {
            uint32_t from = 0, to = 0;
            if (!is_scalar_float(type_of(w[3]), from) || !is_scalar_float(w[1], to) || from < 16 || to < 16)
                return false;
            lanes = ids[w[3]].lanes;
            break;
        }
        case spv::OpCompositeExtract:
            if (n != 5 || w[4] >= 4)
                return false;
            lanes[0] = lane(w[3], w[4]);
            break;
        case spv::OpCompositeInsert:
            if (n != 6 || w[5] >= 4 || !known(w[3]) || !known(w[4]))
                return false;
            lanes = ids[w[4]].lanes;
            lanes[w[5]] = lane(w[3], 0);
            break;
        case spv::OpCompositeConstruct: {
            uint32_t to = 0;
            for (uint32_t i = 3; i < n; i++) {
                const uint32_t part = known(w[i]) ? width(type_of(w[i])) : 0;
                if (part == 0 || to + part > 4)
                    return false;
                for (uint32_t c = 0; c < part; c++)
                    lanes[to++] = lane(w[i], c);
            }
            break;
        }
        case spv::OpVectorShuffle: {
            if (n < 5 || n - 5 > 4 || !known(w[3]) || !known(w[4]))
                return false;
            const uint32_t left = width(type_of(w[3])), right = width(type_of(w[4]));
            for (uint32_t c = 0; c + 5 < n; c++) {
                const uint32_t from = w[5 + c];
                if (from == 0xFFFFFFFFu)
                    continue;
                if (from >= left + right)
                    return false;
                lanes[c] = from < left ? lane(w[3], from) : lane(w[4], from - left);
            }
            break;
        }
        case spv::OpFAdd:
        case spv::OpFSub:
            for (uint32_t c = 0; c < channels; c++) {
                const Lane a = lane(w[3], c), b = lane(w[4], c);
                if (a.kind == Kind::Free && b.kind == Kind::Free)
                    continue;
                if (a.kind == Kind::Sum && b.kind == Kind::Free)
                    lanes[c] = a;
                else if (op == spv::OpFAdd && a.kind == Kind::Free && b.kind == Kind::Sum)
                    lanes[c] = b;
                else
                    return false;
            }
            break;
        case spv::OpFMul:
            for (uint32_t c = 0; c < channels; c++) {
                const Lane a = lane(w[3], c), b = lane(w[4], c);
                if (a.kind == Kind::Free && b.kind == Kind::Free)
                    continue;
                if (a.kind == Kind::Sum && is_one(w[4], c))
                    lanes[c] = a;
                else if (b.kind == Kind::Sum && is_one(w[3], c))
                    lanes[c] = b;
                else
                    return false;
            }
            break;
        case spv::OpFOrdGreaterThan:
        case spv::OpFOrdLessThan:
        case spv::OpFOrdGreaterThanEqual:
        case spv::OpFOrdLessThanEqual: {
            const bool greater = op == spv::OpFOrdGreaterThan || op == spv::OpFOrdGreaterThanEqual;
            for (uint32_t c = 0; c < channels; c++) {
                const Lane a = lane(w[3], c);
                float limit;
                if (a.kind == Kind::Free && lane(w[4], c).kind == Kind::Free)
                    continue;
                if (a.kind != Kind::Sum || !is_limit(w[4], c) || !constant(w[4], c, limit) || (limit > 0) != greater)
                    return false;
                lanes[c] = { Kind::AtLimit, a.of };
            }
            break;
        }
        case spv::OpSelect: {
            const bool one_answer = width(type_of(w[3])) == 1;
            for (uint32_t c = 0; c < channels; c++) {
                const Lane when = lane(w[3], one_answer ? 0 : c), a = lane(w[4], c), b = lane(w[5], c);
                if (when.kind == Kind::Free) {
                    if (a != b || a.kind == Kind::AtLimit)
                        return false;
                    lanes[c] = a;
                } else if (when.kind == Kind::AtLimit && !(one_answer && channels != 1) && is_limit(w[4], c) && b == Lane{ Kind::Sum, when.of }) {
                    lanes[c] = b;
                } else {
                    return false;
                }
            }
            break;
        }
        case spv::OpExtInst: {
            if (w[3] != glsl)
                return false;
            const uint32_t *operand = &w[5];
            const uint32_t operands = n - 5;
            switch (w[4]) {
            case GLSLstd450FMin:
            case GLSLstd450NMin:
            case GLSLstd450FMax:
            case GLSLstd450NMax:
            case GLSLstd450FClamp:
            case GLSLstd450NClamp:
                for (uint32_t c = 0; c < channels; c++) {
                    uint32_t sum = operands;
                    for (uint32_t i = 0; i < operands; i++) {
                        if (lane(operand[i], c).kind == Kind::Free)
                            continue;
                        if (lane(operand[i], c).kind != Kind::Sum || sum != operands)
                            return false;
                        sum = i;
                    }
                    if (sum == operands)
                        continue;
                    const bool clamp = w[4] == GLSLstd450FClamp || w[4] == GLSLstd450NClamp;
                    const bool least = w[4] == GLSLstd450FMin || w[4] == GLSLstd450NMin;
                    if (clamp && sum != 0)
                        return false;
                    for (uint32_t i = 0; i < operands; i++) {
                        float limit;
                        if (i == sum)
                            continue;
                        if (!is_limit(operand[i], c) || !constant(operand[i], c, limit) || (limit > 0) != (clamp ? i == 2 : least))
                            return false;
                    }
                    lanes[c] = lane(operand[sum], c);
                }
                break;
            case GLSLstd450Fma:
                for (uint32_t c = 0; c < channels; c++) {
                    const Lane a = lane(operand[0], c), b = lane(operand[1], c), d = lane(operand[2], c);
                    if (a.kind == Kind::Free && b.kind == Kind::Free) {
                        if (d.kind == Kind::AtLimit)
                            return false;
                        lanes[c] = d;
                    } else if (d.kind == Kind::Free && a.kind == Kind::Sum && is_one(operand[1], c)) {
                        lanes[c] = a;
                    } else if (d.kind == Kind::Free && b.kind == Kind::Sum && is_one(operand[0], c)) {
                        lanes[c] = b;
                    } else {
                        return false;
                    }
                }
                break;
            default:
                return false;
            }
            break;
        }
        default:
            return false;
        }
        keep(lanes);
    }
    return fetched && stored;
}

} // namespace

bool adds_to_fetched_colour(const uint32_t *words, const size_t word_count, const uint32_t write_mask) {
    return Follower(words, word_count).run(write_mask);
}

} // namespace shader
