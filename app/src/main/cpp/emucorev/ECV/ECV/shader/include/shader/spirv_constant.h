// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
#pragma once

#include <SPIRV/spirv.hpp>

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace shader {

// Channel `lane` of a float constant of a module (a scalar counts for lane 0 only). definition_of(id): the words of the instruction that
// defines the id, nullptr where there is none. False: not a constant of 16 or 32 bit floats.
template <typename DefinitionOf>
bool float_constant_lane(const DefinitionOf &definition_of, const uint32_t id, const uint32_t lane, float &value) {
    const uint32_t *w = definition_of(id);
    if (!w)
        return false;
    const spv::Op op = static_cast<spv::Op>(w[0] & 0xFFFFu);
    if (op == spv::OpConstantComposite)
        return lane + 3 < (w[0] >> 16) && float_constant_lane(definition_of, w[3 + lane], 0, value);
    if (op == spv::OpConstantNull) {
        value = 0.0f;
        return true;
    }
    const uint32_t *type = op == spv::OpConstant ? definition_of(w[1]) : nullptr;
    if (!type || (type[0] & 0xFFFFu) != spv::OpTypeFloat)
        return false;
    const uint32_t word = w[3];
    if (type[2] == 32) {
        value = std::bit_cast<float>(word);
        return true;
    }
    if (type[2] != 16)
        return false;
    const uint32_t exponent = (word >> 10) & 0x1Fu, mantissa = word & 0x3FFu;
    value = exponent == 0x1Fu ? (mantissa ? NAN : INFINITY)
        : exponent            ? std::ldexp(static_cast<float>(mantissa | 0x400u), static_cast<int>(exponent) - 25)
                              : std::ldexp(static_cast<float>(mantissa), -24);
    if (word & 0x8000u)
        value = -value;
    return true;
}

constexpr float LARGEST_HALF = 65504.0f;

} // namespace shader
