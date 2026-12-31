#pragma once

#include <gxm/types.h>
#include <shader/hints.h>
#include <shader/texel_range.h>
#include <shader/vertex_pull.h>
#include <util/hash.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <vector>

namespace renderer {
// Other formats retain their existing cache identity. Alpha-only surfaces
// compile different fragment code despite sharing the same GXP and R8 storage.
inline Sha256Hash fragment_shader_variant_hash(const Sha256Hash &hash, SceGxmColorFormat format, bool raw_input = false, uint32_t vertex_output_mask = 0xFFFFFFFFu) {
    if (vertex_output_mask != 0xFFFFFFFFu) {
        std::array<uint8_t, 40> tagged{};
        const auto surface_hash = fragment_shader_variant_hash(hash, format, raw_input);
        std::copy(surface_hash.begin(), surface_hash.end(), tagged.begin());
        tagged[32] = 'I'; tagged[33] = 'T'; tagged[34] = 'E'; tagged[35] = 'R';
        for (uint32_t i = 0; i < 4; ++i)
            tagged[36 + i] = static_cast<uint8_t>(vertex_output_mask >> (i * 8));
        return sha256(tagged.data(), tagged.size());
    }
    if (raw_input) {
        std::array<uint8_t, 36> tagged{};
        const auto surface_hash = fragment_shader_variant_hash(hash, format, false);
        std::copy(surface_hash.begin(), surface_hash.end(), tagged.begin());
        tagged[32] = 'R'; tagged[33] = 'A'; tagged[34] = 'W'; tagged[35] = 'I';
        return sha256(tagged.data(), tagged.size());
    }
    if (format != SCE_GXM_COLOR_FORMAT_U8_A)
        return hash;
    std::array<uint8_t, 36> tagged{};
    std::copy(hash.begin(), hash.end(), tagged.begin());
    tagged[32] = 'U';
    tagged[33] = '8';
    tagged[34] = '_';
    tagged[35] = 'A';
    return sha256(tagged.data(), tagged.size());
}

// Canonical byte description of every input of shader::convert_gxp (Vulkan target) other than the
// program binary and the device features. Two compilations with equal program hash and equal bytes
// produce the same SPIR-V, so this is the identity of a shader module and of its disk cache entry.
// Only what the recompiler reads for that stage is serialized, so unrelated state (for example the
// color format while compiling a vertex shader, or textures the program never samples) does not split
// the cache. Reads in shader/src/spirv_recompiler.cpp:
//  - hints.attributes (regIndex, format, componentCount): vertex only (scaled/rgb attribute emulation and
//    stripped-symbol attribute creation)
//  - hints.vertex_streams with the stream (index, stride, instancing) and offset of every attribute the shader pulls from guest
//    memory (vertex_attribute_is_pulled): vertex only
//  - hints.vertex_textures / fragment_textures: component type and count of every sampled slot
//  - hints.color_format, raw_color_attachment_input, vertex_output_mask, sampler_casts: fragment only
//  - maskupdate: changes the generated entry point
// used_textures_mask is gxp::get_textures_used() of the program (bit i = texture slot i).
// Canonical texture format identity covering ONLY what shader::convert_gxp reads
// (gxp_parser.cpp: get_texture_component_type + get_texture_component_count, texel_range.h: the range of the texels).
// Equivalent layouts like U8U8U8U8_ABGR / RGBA / UBC1..3 / U4U4U4U4 share one SPIR-V module.
inline uint32_t canonical_texture_hint_key(SceGxmTextureFormat format) {
    const auto base = static_cast<SceGxmTextureBaseFormat>(static_cast<uint32_t>(format) & SCE_GXM_TEXTURE_BASE_FORMAT_MASK);
    const uint32_t swizzle = static_cast<uint32_t>(format) & SCE_GXM_TEXTURE_SWIZZLE_MASK;

    uint32_t comp_type = 0; // UNK
    uint32_t comp_count = 4;

    switch (base) {
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8:
        comp_type = 1;
        comp_count = (swizzle == SCE_GXM_TEXTURE_SWIZZLE1_R) ? 1u : 4u;
        break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8U8:
        comp_type = 1;
        comp_count = (swizzle == SCE_GXM_TEXTURE_SWIZZLE2_GR) ? 2u : 4u;
        break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U4U4U4U4:
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8U3U3U2:
    case SCE_GXM_TEXTURE_BASE_FORMAT_U1U5U5U5:
    case SCE_GXM_TEXTURE_BASE_FORMAT_U5U6U5:
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8U8:
    case SCE_GXM_TEXTURE_BASE_FORMAT_P4:
    case SCE_GXM_TEXTURE_BASE_FORMAT_P8:
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8:
    case SCE_GXM_TEXTURE_BASE_FORMAT_PVRT2BPP:
    case SCE_GXM_TEXTURE_BASE_FORMAT_PVRT4BPP:
    case SCE_GXM_TEXTURE_BASE_FORMAT_PVRTII2BPP:
    case SCE_GXM_TEXTURE_BASE_FORMAT_PVRTII4BPP:
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC1:
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC2:
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC3:
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC4:
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC5:
        comp_type = 1;
        break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_S5S5U6:
    case SCE_GXM_TEXTURE_BASE_FORMAT_SBC4:
    case SCE_GXM_TEXTURE_BASE_FORMAT_SBC5:
    case SCE_GXM_TEXTURE_BASE_FORMAT_YUV420P2:
    case SCE_GXM_TEXTURE_BASE_FORMAT_YUV420P3:
    case SCE_GXM_TEXTURE_BASE_FORMAT_YUV422:
        comp_type = 8; // read like the ones above, but not only within [0, 1] (shader::texture_is_unit)
        break;

    case SCE_GXM_TEXTURE_BASE_FORMAT_S8:
        comp_type = 2;
        comp_count = (swizzle == SCE_GXM_TEXTURE_SWIZZLE1_R) ? 1u : 4u;
        break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_S8S8:
        comp_type = 2;
        comp_count = (swizzle == SCE_GXM_TEXTURE_SWIZZLE2_GR) ? 2u : 4u;
        break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_S8S8S8S8:
    case SCE_GXM_TEXTURE_BASE_FORMAT_X8S8S8U8:
    case SCE_GXM_TEXTURE_BASE_FORMAT_S8S8S8:
        comp_type = 2;
        break;

    case SCE_GXM_TEXTURE_BASE_FORMAT_U16:
        comp_type = 3;
        comp_count = (swizzle == SCE_GXM_TEXTURE_SWIZZLE1_R) ? 1u : 4u;
        break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U16U16:
        comp_type = 3;
        comp_count = (swizzle == SCE_GXM_TEXTURE_SWIZZLE2_GR) ? 2u : 4u;
        break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U2U10U10U10:
        comp_type = 3;
        break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U16U16U16U16:
        comp_type = 9; // likewise
        break;

    case SCE_GXM_TEXTURE_BASE_FORMAT_S16:
        comp_type = 4;
        comp_count = (swizzle == SCE_GXM_TEXTURE_SWIZZLE1_R) ? 1u : 4u;
        break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_S16S16:
        comp_type = 4;
        comp_count = (swizzle == SCE_GXM_TEXTURE_SWIZZLE2_GR) ? 2u : 4u;
        break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_S16S16S16S16:
        comp_type = 4;
        break;

    case SCE_GXM_TEXTURE_BASE_FORMAT_F16:
        comp_type = 5;
        comp_count = (swizzle == SCE_GXM_TEXTURE_SWIZZLE1_R) ? 1u : 4u;
        break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_F16F16:
        comp_type = 5;
        comp_count = (swizzle == SCE_GXM_TEXTURE_SWIZZLE2_GR) ? 2u : 4u;
        break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_SE5M9M9M9:
    case SCE_GXM_TEXTURE_BASE_FORMAT_F11F11F10:
    case SCE_GXM_TEXTURE_BASE_FORMAT_F16F16F16F16:
    case SCE_GXM_TEXTURE_BASE_FORMAT_U2F10F10F10:
        comp_type = 5;
        break;

    case SCE_GXM_TEXTURE_BASE_FORMAT_F32:
    case SCE_GXM_TEXTURE_BASE_FORMAT_F32M:
    case SCE_GXM_TEXTURE_BASE_FORMAT_U32:
    case SCE_GXM_TEXTURE_BASE_FORMAT_S32:
        comp_type = 6;
        comp_count = (swizzle == SCE_GXM_TEXTURE_SWIZZLE1_R) ? 1u : 4u;
        break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_F32F32:
    case SCE_GXM_TEXTURE_BASE_FORMAT_U32U32:
        comp_type = 6;
        comp_count = (swizzle == SCE_GXM_TEXTURE_SWIZZLE2_GR) ? 2u : 4u;
        break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_X8U24:
        comp_type = 7; // read like the ones above, but never above 1 (shader::texture_fits_half)
        comp_count = 1u;
        break;

    default:
        break;
    }

    return (comp_type << 8) | comp_count;
}

// What the texture formats of a draw change in its fragment shader. type_units / count_units: the units whose component type / count
// the program depends on, range_units: the units it reads, where the range of the texels makes another module (shader/hint_use.h). 0 for a program that does not depend on them, and for plain 8-bit colour textures.
inline uint64_t fragment_format_key(uint32_t type_units, uint32_t count_units, uint32_t range_units, const SceGxmTextureFormat *textures) {
    uint64_t key = 0;
    for (uint32_t units = type_units | count_units | range_units; units; units &= units - 1) {
        const uint32_t unit = static_cast<uint32_t>(std::countr_zero(units));
        uint32_t format = canonical_texture_hint_key(textures[unit]);
        if (!((type_units >> unit) & 1))
            format = (((count_units >> unit) & 1) ? format & 0xFF : 4) | (!((range_units >> unit) & 1) || shader::texture_is_unit(textures[unit]) ? 0x100 : shader::texture_fits_half(textures[unit]) ? 0x500 : 0x600);
        if (format != 0x104)
            key = (key ^ (format | (unit << 16) | 0x1000000u)) * 0x9E3779B97F4A7C15ull;
    }
    return key;
}

inline uint32_t canonical_color_hint_key(SceGxmColorFormat format) {
    if (format == SCE_GXM_COLOR_FORMAT_U8_A)
        return static_cast<uint32_t>(SCE_GXM_COLOR_FORMAT_U8_A);
    return static_cast<uint32_t>(format) & SCE_GXM_COLOR_BASE_FORMAT_MASK;
}

inline std::vector<uint8_t> vulkan_shader_variant_key_bytes(bool is_vertex, const shader::Hints &hints, uint32_t used_textures_mask, bool maskupdate) {
    std::vector<uint8_t> bytes;
    bytes.reserve(64 + (is_vertex && hints.attributes ? hints.attributes->size() * 7 : 0));
    const auto put = [&](uint32_t value, int byte_count) {
        for (int i = 0; i < byte_count; ++i)
            bytes.push_back(static_cast<uint8_t>(value >> (i * 8)));
    };

    put('V' | ('S' << 8) | ('V' << 16) | ('2' << 24), 4);
    put(is_vertex ? 1 : 0, 1);
    put(maskupdate ? 1 : 0, 1);
    put(used_textures_mask, 4);

    const SceGxmTextureFormat *textures = is_vertex ? hints.vertex_textures : hints.fragment_textures;
    for (uint32_t i = 0; i < SCE_GXM_MAX_TEXTURE_UNITS; ++i) {
        if (used_textures_mask & (1u << i))
            put(canonical_texture_hint_key(textures[i]), 4);
    }

    if (is_vertex) {
        if (hints.attributes) {
            put(1, 1);
            put(static_cast<uint32_t>(hints.attributes->size()), 4);
            for (const SceGxmVertexAttribute &attribute : *hints.attributes) {
                put(attribute.regIndex, 2);
                put(static_cast<uint32_t>(attribute.format), 4);
                put(attribute.componentCount, 1);
            }
            // pulled attributes (the identity of a shader that pulls nothing is unchanged)
            if (hints.vertex_streams) {
                for (const SceGxmVertexAttribute &attribute : *hints.attributes) {
                    if (attribute.streamIndex >= hints.vertex_streams->size())
                        continue;
                    const SceGxmVertexStream &stream = (*hints.vertex_streams)[attribute.streamIndex];
                    if (!hints.vertices_computed && !shader::vertex_attribute_is_pulled(attribute, stream))
                        continue;
                    put(0x50, 1);
                    put(attribute.regIndex, 2);
                    put(attribute.streamIndex, 2);
                    put(attribute.offset, 2);
                    put(stream.stride, 2);
                    put(shader::vertex_stream_is_instanced(stream) ? 1 : 0, 1);
                }
            }
        } else {
            put(0, 1);
        }
        // only the compute shader of a program carries this byte
        if (hints.vertices_computed)
            put(0x43, 1);
    } else {
        put(canonical_color_hint_key(hints.color_format), 4);
        put(hints.raw_color_attachment_input ? 1 : 0, 1);
        put(hints.vertex_output_mask, 4);
        // only a multisampled fetch variant carries this byte: the identity of every other shader module is unchanged
        if (hints.ms_color_input)
            put(0x4D, 1);
        // likewise the lifted fetch variant (fetch_lift.h)
        if (hints.fetch_as_one)
            put(0x4C, 1);
        if (hints.fetch_as_blend)
            put(0x42, 1);
        if (hints.fetch_watched)
            put(0x57, 1);
        if (hints.fetch_slope)
            put(0x53, 1);
        if (hints.fetch_as_zero)
            put(0x41, 1);
        // and the one with the corrections of casted textures
        if (hints.sampler_casts)
            put(0x43, 1);
    }
    return bytes;
}

inline Sha256Hash vulkan_shader_variant_hash(const Sha256Hash &program_hash, bool is_vertex, const shader::Hints &hints, uint32_t used_textures_mask, bool maskupdate) {
    std::vector<uint8_t> data(program_hash.begin(), program_hash.end());
    const std::vector<uint8_t> key = vulkan_shader_variant_key_bytes(is_vertex, hints, used_textures_mask, maskupdate);
    data.insert(data.end(), key.begin(), key.end());
    return sha256(data.data(), data.size());
}

// What tells two fragment variants without maskupdate apart, as plain words: equal keys <=> equal bytes of vulkan_shader_variant_key_bytes
// and the same program. For lookups made per draw, where building the bytes and their SHA-256 costs more than the draw's other state.
struct FragmentVariantKey {
    Sha256Hash program{};
    uint32_t used_textures_mask = 0;
    std::array<uint32_t, SCE_GXM_MAX_TEXTURE_UNITS> textures{};
    uint32_t color = 0;
    uint32_t vertex_output_mask = 0;
    uint32_t flags = 0;

    FragmentVariantKey() = default;
    FragmentVariantKey(const Sha256Hash &program_hash, const shader::Hints &hints, uint32_t textures_mask)
        : program(program_hash)
        , used_textures_mask(textures_mask)
        , color(canonical_color_hint_key(hints.color_format))
        , vertex_output_mask(hints.vertex_output_mask)
        , flags((hints.raw_color_attachment_input ? 1u : 0u) | (hints.ms_color_input ? 2u : 0u) | (hints.fetch_as_one ? 4u : 0u) | (hints.sampler_casts ? 8u : 0u) | (hints.fetch_as_blend ? 16u : 0u) | (hints.fetch_watched ? 32u : 0u) | (hints.fetch_as_zero ? 64u : 0u) | (hints.fetch_slope ? 128u : 0u)) {
        for (uint32_t i = 0; i < SCE_GXM_MAX_TEXTURE_UNITS; ++i) {
            if (textures_mask & (1u << i))
                textures[i] = canonical_texture_hint_key(hints.fragment_textures[i]);
        }
    }

    bool operator==(const FragmentVariantKey &) const = default;

    struct Hash {
        size_t operator()(const FragmentVariantKey &key) const {
            // the program hash is uniform already, the variants of one program are few
            uint64_t value;
            std::memcpy(&value, key.program.data(), sizeof(value));
            const auto mix = [&value](uint32_t word) { value = (value ^ word) * 0x9E3779B97F4A7C15ull; value ^= value >> 32; };
            for (const uint32_t texture : key.textures)
                mix(texture);
            mix(key.color);
            mix(key.vertex_output_mask);
            mix(key.flags);
            return static_cast<size_t>(value);
        }
    };
};

inline uint64_t alpha_surface_pipeline_key(uint64_t key, SceGxmColorFormat format) {
    return format == SCE_GXM_COLOR_FORMAT_U8_A ? key ^ 0x41d9a8e527c6b30fULL : key;
}
}
