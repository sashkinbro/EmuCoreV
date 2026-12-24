// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

#pragma once

#include <features/state.h>
#include <gxm/functions.h>
#include <gxm/types.h>
#include <shader/fragment_output.h>
#include <shader/gxp_parser.h>
#include <shader/hints.h>

#include <cstdint>

namespace shader {

// Which texture units a fragment program needs to know the format of. The formats are only known when the game draws; a program that
// does not depend on them has one translation, which can be made (and given to the driver) as soon as the game creates the program.
struct FragmentTextureUse {
    uint32_t type = 0; // units whose component type reaches the shader
    uint32_t count = 0; // units whose component count reaches the shader
    uint32_t range = 0; // units read at all: a 32-bit texture may return more than a half holds, any other cannot
};

inline FragmentTextureUse fragment_texture_use(const SceGxmProgram &program) {
    FragmentTextureUse use;
    const auto varyings = program.vertex_varyings();
    if (!program.is_fragment() || !varyings)
        return { 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu };

    // textures read before the program starts: the descriptor names the type of the result, or leaves it to the texture
    const auto *descriptor = varyings->frag_attribute_descriptor();
    for (uint32_t i = 0; i < varyings->varyings_count; i++, descriptor++) {
        if ((descriptor->attribute_info & 0x40F) == 0xF || descriptor->resource_index >= SCE_GXM_MAX_TEXTURE_UNITS)
            continue;
        const uint32_t unit = 1u << descriptor->resource_index;
        use.range |= unit;
        if (((descriptor->component_info >> 4) & 3) == 0)
            use.type |= unit;
        if ((descriptor->component_info & 0x40) == 0x40 || (use.type & unit))
            use.count |= unit;
    }

    // textures read by SMP: the instruction names the type of the result, or leaves it to the texture; the number of components it
    // writes is always the texture's
    bool reads = false, reads_untyped = false;
    const auto scan = [&](const uint64_t *begin, const uint64_t *end) {
        for (const uint64_t *word = begin; word < end; ++word) {
            if ((*word >> 59) != 0b11100)
                continue;
            reads = true;
            reads_untyped = reads_untyped || detail::usse_field(*word, detail::USSE_SMP, 'f') <= 1;
        }
    };
    const uint64_t *primary = program.primary_program_start();
    scan(primary, primary + program.primary_program_instr_count);
    scan(program.secondary_program_start(), program.secondary_program_end());
    if (reads) {
        // which register holds which texture is known to the translator only: every texture SMP can reach counts
        uint32_t reachable = 0;
        const auto samplers = program.dependent_sampler();
        for (uint32_t i = 0; i < program.dependent_sampler_count; i++) {
            const uint32_t index = samplers[i].resource_index_layout_offset / 4;
            reachable |= index < 32 ? 1u << index : 0xFFFFFFFFu;
        }
        if (program.texture_buffer_count != 0)
            reachable = 0xFFFFFFFFu;
        use.count |= reachable;
        if (reads_untyped)
            use.type |= reachable;
        use.range |= reachable;
    }
    return use;
}

// Whether no texel of the format is larger in magnitude than the largest half
inline bool texture_fits_half(SceGxmTextureFormat format) {
    if (gxm::get_base_format(format) == SCE_GXM_TEXTURE_BASE_FORMAT_X8U24)
        return true;
    const usse::DataType type = get_texture_component_type(format);
    return type != usse::DataType::F32 && type != usse::DataType::UNK;
}

// Whether every texel of the format is read as values in [0, 1]
inline bool texture_is_unit(SceGxmTextureFormat format) {
    switch (gxm::get_base_format(format)) {
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8:
    case SCE_GXM_TEXTURE_BASE_FORMAT_U4U4U4U4:
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8U3U3U2:
    case SCE_GXM_TEXTURE_BASE_FORMAT_U1U5U5U5:
    case SCE_GXM_TEXTURE_BASE_FORMAT_U5U6U5:
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8U8:
    case SCE_GXM_TEXTURE_BASE_FORMAT_U16:
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8U8:
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8:
    case SCE_GXM_TEXTURE_BASE_FORMAT_U2U10U10U10:
    case SCE_GXM_TEXTURE_BASE_FORMAT_U16U16:
    case SCE_GXM_TEXTURE_BASE_FORMAT_PVRT2BPP:
    case SCE_GXM_TEXTURE_BASE_FORMAT_PVRT4BPP:
    case SCE_GXM_TEXTURE_BASE_FORMAT_PVRTII2BPP:
    case SCE_GXM_TEXTURE_BASE_FORMAT_PVRTII4BPP:
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC1:
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC2:
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC3:
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC4:
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC5:
    case SCE_GXM_TEXTURE_BASE_FORMAT_P4:
    case SCE_GXM_TEXTURE_BASE_FORMAT_P8:
        return true;
    default:
        return false;
    }
}

// The format that stands for every format a program cannot tell apart from this one
inline SceGxmTextureFormat canonical_texture_format(SceGxmTextureFormat format, bool type_used, bool count_used, bool range_used) {
    if (type_used)
        return format;
    const uint8_t count = count_used ? get_texture_component_count(format) : 4;
    if (range_used && !texture_fits_half(format))
        return count == 1 ? SCE_GXM_TEXTURE_FORMAT_F32_R : count == 2 ? SCE_GXM_TEXTURE_FORMAT_F32F32_GR
                                                                      : SCE_GXM_TEXTURE_FORMAT_F32_1RRR;
    return count == 1 ? SCE_GXM_TEXTURE_FORMAT_U8_R : count == 2 ? SCE_GXM_TEXTURE_FORMAT_U8U8_GR
                                                                 : SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR;
}

// Replaces the formats a fragment program does not depend on, so that every draw that would get the same SPIR-V asks for the same
// variant. The shader corpus checks that the translation stays the same word by word (corpus_translate --hints).
inline void canonicalize_fragment_hints(const SceGxmProgram &program, const FeatureState &features, Hints &hints) {
    const FragmentTextureUse use = fragment_texture_use(program);
    for (uint32_t i = 0; i < SCE_GXM_MAX_TEXTURE_UNITS; i++)
        hints.fragment_textures[i] = canonical_texture_format(hints.fragment_textures[i], (use.type >> i) & 1, (use.count >> i) & 1, (use.range >> i) & 1);

    // with the shader interlock the colour surface is a storage image, declared with its format
    if (features.should_use_shader_interlock() || hints.color_format == SCE_GXM_COLOR_FORMAT_U8_A)
        return;
    const bool packed_pixel = (fragment_output_in_surface_layout(program) && fragment_program_packs_bytes(program))
        || (fragment_input_in_surface_layout(program) && fragment_program_returns_input_word(program))
        || (program.is_frag_color_used() && fragment_input_is_surface_word(program));
    const auto varyings = program.vertex_varyings();
    switch (gxm::get_base_format(hints.color_format)) {
    case SCE_GXM_COLOR_BASE_FORMAT_U5U6U5: // dithered
    case SCE_GXM_COLOR_BASE_FORMAT_U1U5U5U5:
    case SCE_GXM_COLOR_BASE_FORMAT_U4U4U4U4:
        return;
    case SCE_GXM_COLOR_BASE_FORMAT_F16F16F16F16: // has the raw alias as a second output
        if (features.preserve_f16_nan_as_u16)
            return;
        break;
    case SCE_GXM_COLOR_BASE_FORMAT_F32F32: // four halves in two floats
        if (!varyings || varyings->output_comp_count > 2)
            return;
        break;
    case SCE_GXM_COLOR_BASE_FORMAT_U8U8U8U8: // the program may handle the packed pixel itself
    case SCE_GXM_COLOR_BASE_FORMAT_U8U8U8:
    case SCE_GXM_COLOR_BASE_FORMAT_S8S8S8S8:
        if (packed_pixel)
            return;
        break;
    default:
        break;
    }
    hints.color_format = packed_pixel ? SCE_GXM_COLOR_FORMAT_F11F11F10_RGB : SCE_GXM_COLOR_FORMAT_U8U8U8U8_ABGR;
}

} // namespace shader
