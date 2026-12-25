// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

#pragma once

#include <gxm/types.h>

#include <algorithm>

// What libgxm of a real console accepts for a texture or a surface, measured with every format, kind and size on the console itself.
namespace gxm::texture_rules {

constexpr uint32_t unsupported = 0x805B0009;
constexpr uint32_t invalid_value = 0x805B0003;

constexpr uint32_t base_of(uint32_t format) { return format & 0x9F000000u; }

// PVRT and UBC: four by four (eight by four) blocks
constexpr bool is_block_format(uint32_t format) {
    const uint32_t base = base_of(format);
    return base >= 0x80000000u && base <= 0x8B000000u;
}

// The error of a format this kind of texture cannot have, 0: allowed
constexpr uint32_t refuse_format(uint32_t format, SceGxmTextureType type) {
    const uint32_t base = base_of(format);
    if (base == 0x16000000u) // a hole between X8U24 and U32
        return invalid_value;
    const bool strided = type == SCE_GXM_TEXTURE_LINEAR_STRIDED;
    if (is_block_format(format))
        return (strided || type == SCE_GXM_TEXTURE_LINEAR || type == SCE_GXM_TEXTURE_TILED) ? unsupported : 0;
    if (base == 0x90000000u || base == 0x91000000u) // YUV420 in two and three planes
        return (strided || type == SCE_GXM_TEXTURE_SWIZZLED) ? unsupported : 0;
    if (base == 0x92000000u) // YUV422
        return type == SCE_GXM_TEXTURE_SWIZZLED ? unsupported : 0;
    if (base == 0x98000000u) // U8U8U8
        return strided ? unsupported : 0;
    return 0;
}

constexpr uint32_t data_alignment(uint32_t format) { return is_block_format(format) ? 8 : 4; }

// sceGxmTextureSetFormat changes a format only into one of the same class; blocks, YUV and palettes are in the class of 32 bits
constexpr uint32_t texel_class(uint32_t format) {
    const uint32_t base = base_of(format);
    if (base == 0x98000000u || base == 0x99000000u)
        return 3;
    if (base >= 0x80000000u)
        return 4;
    if (base <= 0x01000000u)
        return 1;
    if (base <= 0x0B000000u)
        return 2;
    return base <= 0x1A000000u ? 4 : 8;
}

// The size of a texel in bits as libgxm compares it for a program of SDK 2.00 or later. The YUV formats fit nothing.
constexpr uint32_t texel_bits(uint32_t format) {
    switch (base_of(format)) {
    case 0x80000000u: // PVRT with two bits
    case 0x82000000u:
        return 2;
    case 0x81000000u: // PVRT with four bits, the blocks of eight bytes, the palette of 16 colours
    case 0x83000000u:
    case 0x85000000u:
    case 0x88000000u:
    case 0x89000000u:
    case 0x94000000u:
        return 4;
    case 0x86000000u: // the blocks of sixteen bytes, the palette of 256 colours
    case 0x87000000u:
    case 0x8A000000u:
    case 0x8B000000u:
    case 0x95000000u:
        return 8;
    case 0x90000000u:
    case 0x91000000u:
    case 0x92000000u:
        return 0;
    default:
        break;
    }
    constexpr uint32_t bits_of_class[] = { 0, 8, 16, 24, 32, 0, 0, 0, 64 };
    return bits_of_class[texel_class(format)];
}

constexpr uint32_t SDK_COMPARES_TEXEL_BITS = 0x02000000;

// The error of sceGxmTextureSetFormat, 0: allowed. YUV formats are not looked at here, only when a texture is made.
// `sdk`: the version the program was made with, 0 when it states none
constexpr uint32_t refuse_format_change(uint32_t before, uint32_t format, SceGxmTextureType type, uint32_t sdk) {
    const uint32_t base = base_of(format);
    if (sdk >= SDK_COMPARES_TEXEL_BITS) {
        if (const uint32_t refused = refuse_format(format, type))
            return refused;
        const uint32_t bits = texel_bits(format);
        return bits != 0 && bits == texel_bits(before) ? 0 : unsupported;
    }
    if (base < 0x90000000u) {
        if (const uint32_t refused = refuse_format(format, type))
            return refused;
    }
    return texel_class(format) == texel_class(before) ? 0 : unsupported;
}

// The smallest level of a tiled texture is one tile
constexpr bool tiled_levels_fit(uint32_t width, uint32_t height, uint32_t mip_count) {
    const uint32_t last = std::max(mip_count, 1u) - 1;
    return (width >> last) >= 32 && (height >> last) >= 32;
}

constexpr bool address_mode_allowed(SceGxmTextureType type, uint32_t format, uint32_t mode) {
    if (type == SCE_GXM_TEXTURE_CUBE || type == SCE_GXM_TEXTURE_CUBE_ARBITRARY || type == SCE_GXM_TEXTURE_LINEAR_STRIDED)
        return mode == SCE_GXM_TEXTURE_ADDR_CLAMP;
    if (mode == SCE_GXM_TEXTURE_ADDR_MIRROR)
        return type == SCE_GXM_TEXTURE_SWIZZLED;
    if (mode >= SCE_GXM_TEXTURE_ADDR_REPEAT_IGNORE_BORDER) // the border lies in the data of a swizzled texture of plain texels
        return (type == SCE_GXM_TEXTURE_SWIZZLED || type == SCE_GXM_TEXTURE_SWIZZLED_ARBITRARY) && base_of(format) < 0x80000000u;
    return true;
}

// A strided texture keeps (stride / 4 - 1) in the filter, mip, lod bits and, for more than 32 KB, in the lowest bits of the word
inline void put_stride(SceGxmTexture &texture, uint32_t bytes) {
    const uint32_t units = (bytes >> 2) - 1;
    texture.mip_filter = units & 1;
    texture.min_filter = (units >> 1) & 3;
    texture.mip_count = (units >> 3) & 15;
    texture.lod_bias = (units >> 7) & 63;
    texture.unk0 = (units >> 13) << 1;
}

constexpr bool depth_format_exists(uint32_t format) {
    switch (format) {
    case SCE_GXM_DEPTH_STENCIL_FORMAT_DF32:
    case SCE_GXM_DEPTH_STENCIL_FORMAT_S8:
    case SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8:
    case SCE_GXM_DEPTH_STENCIL_FORMAT_DF32M:
    case SCE_GXM_DEPTH_STENCIL_FORMAT_DF32M_S8:
    case SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24:
    case SCE_GXM_DEPTH_STENCIL_FORMAT_D16:
        return true;
    default:
        return false;
    }
}

} // namespace gxm::texture_rules
