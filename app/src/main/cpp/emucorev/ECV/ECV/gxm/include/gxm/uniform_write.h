// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <gxm/types.h>

#include <algorithm>
#include <cstdint>
#include <cstring>

void float_to_half(const float *src, std::uint16_t *dest, const int total); // util/bytes.h

namespace gxm {

// How the values of a uniform lie in its buffer, for every type and width as the console writes them (programs twin44 and
// twin45): a scalar takes four bytes; a vector is packed and the next one starts on eight bytes for floats and halves, on four
// for the integers. Nothing is written when the call reaches past the parameter.
struct UniformLayout {
    uint32_t value = 0; // bytes of one component, 0: a type the function does not take
    uint32_t stride = 0; // bytes from one vector to the next

    static constexpr UniformLayout of(SceGxmParameterType type, uint32_t components) {
        uint32_t value = 0, align = 4;
        switch (type) {
        case SCE_GXM_PARAMETER_TYPE_F32: value = 4, align = 8; break;
        case SCE_GXM_PARAMETER_TYPE_F16: value = 2, align = 8; break;
        case SCE_GXM_PARAMETER_TYPE_U32:
        case SCE_GXM_PARAMETER_TYPE_S32: value = 4; break;
        case SCE_GXM_PARAMETER_TYPE_U16:
        case SCE_GXM_PARAMETER_TYPE_S16: value = 2; break;
        case SCE_GXM_PARAMETER_TYPE_U8:
        case SCE_GXM_PARAMETER_TYPE_S8: value = 1; break;
        default: return {};
        }
        return { value, components == 1 ? 4 : (value * components + align - 1) & ~(align - 1) };
    }
};

namespace detail {
template <typename T>
void scatter_uniform(uint8_t *vectors, uint32_t stride, uint32_t components, uint32_t first, uint32_t count, const float *source) {
    uint8_t *vector = vectors + first / components * stride;
    uint32_t at = first % components;
    T run[4];
    while (count > 0) {
        const uint32_t part = std::min(components - at, count);
        for (uint32_t i = 0; i < part; i++)
            run[i] = static_cast<T>(source[i]);
        std::memcpy(vector + at * sizeof(T), run, part * sizeof(T));
        source += part;
        count -= part;
        vector += stride;
        at = 0;
    }
}
struct Half {
    uint16_t bits;
    Half() = default;
    explicit Half(float value) { float_to_half(&value, &bits, 1); }
};
} // namespace detail

// sceGxmSetUniformDataF without the checks of its pointers. `buffer` is the start of the uniform buffer.
inline int write_uniform(void *buffer, const SceGxmProgramParameter &parameter, uint32_t first, uint32_t count, const float *source) {
    const uint32_t components = parameter.component_count;
    const UniformLayout layout = UniformLayout::of(parameter.type, components);
    if (layout.value == 0 || components == 0 || components > 4)
        return SCE_GXM_ERROR_UNSUPPORTED;
    if (uint64_t{ first } + count > uint64_t{ parameter.array_size } * components)
        return SCE_GXM_ERROR_INVALID_VALUE;

    uint8_t *const vectors = static_cast<uint8_t *>(buffer) + size_t{ parameter.resource_index } * sizeof(float);
    switch (parameter.type) {
    case SCE_GXM_PARAMETER_TYPE_F32:
        // by far the most frequent: floats that lie in the buffer without gaps
        if (components != 3 || first + count <= 3)
            std::memcpy(vectors + first * sizeof(float), source, count * sizeof(float));
        else
            detail::scatter_uniform<float>(vectors, layout.stride, components, first, count, source);
        break;
    case SCE_GXM_PARAMETER_TYPE_F16: detail::scatter_uniform<detail::Half>(vectors, layout.stride, components, first, count, source); break;
    case SCE_GXM_PARAMETER_TYPE_U32: detail::scatter_uniform<uint32_t>(vectors, layout.stride, components, first, count, source); break;
    case SCE_GXM_PARAMETER_TYPE_S32: detail::scatter_uniform<int32_t>(vectors, layout.stride, components, first, count, source); break;
    case SCE_GXM_PARAMETER_TYPE_U16: detail::scatter_uniform<uint16_t>(vectors, layout.stride, components, first, count, source); break;
    case SCE_GXM_PARAMETER_TYPE_S16: detail::scatter_uniform<int16_t>(vectors, layout.stride, components, first, count, source); break;
    case SCE_GXM_PARAMETER_TYPE_U8: detail::scatter_uniform<uint8_t>(vectors, layout.stride, components, first, count, source); break;
    default: detail::scatter_uniform<int8_t>(vectors, layout.stride, components, first, count, source); break;
    }
    return 0;
}

} // namespace gxm
