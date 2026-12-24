// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
// Copyright (c) 2009 Benjamin Dobell, Glass Echidna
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

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>

#include <gxm/functions.h>
#include <gxm/types.h>
#include <renderer/functions.h>
#include <renderer/bc_decode.h>
#include <util/log.h>

namespace renderer::texture {

bool convert_base_texture_format_to_base_color_format(SceGxmTextureBaseFormat format, SceGxmColorBaseFormat &color_format) {
    switch (format) {
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8U8:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_U8U8U8U8;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_U8U8U8;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U5U6U5:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_U5U6U5;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U1U5U5U5:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_U1U5U5U5;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U4U4U4U4:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_U4U4U4U4;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8U3U3U2:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_U8U3U3U2;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_F16:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_F16;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_F16F16:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_F16F16;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_F32:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_F32;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_S16:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_S16;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_S16S16:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_S16S16;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U16:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_U16;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U16U16:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_U16U16;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U2U10U10U10:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_U2U10U10U10;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_U8;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_S8:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_S8;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_S5S5U6:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_S5S5U6;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8U8:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_U8U8;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_S8S8:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_S8S8;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_S8S8S8S8:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_S8S8S8S8;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_F16F16F16F16:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_F16F16F16F16;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_F32F32:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_F32F32;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_F11F11F10:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_F11F11F10;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_SE5M9M9M9:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_SE5M9M9M9;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U2F10F10F10:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_U2F10F10F10;
        return true;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U32U32:
        color_format = SCE_GXM_COLOR_BASE_FORMAT_F32F32;
        return true;
    default:
        return false;
    }
}

SceGxmTextureBaseFormat get_matching_decompressed_format(SceGxmTextureBaseFormat fmt) {
    switch (fmt) {
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC4:
        return SCE_GXM_TEXTURE_BASE_FORMAT_U8;
    case SCE_GXM_TEXTURE_BASE_FORMAT_SBC4:
        return SCE_GXM_TEXTURE_BASE_FORMAT_S8;
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC5:
        return SCE_GXM_TEXTURE_BASE_FORMAT_U8U8;
    case SCE_GXM_TEXTURE_BASE_FORMAT_SBC5:
        return SCE_GXM_TEXTURE_BASE_FORMAT_S8S8;
    default:
        // BC1/2/3
        return SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8U8;
    }
}

bool is_astc_format(SceGxmTextureBaseFormat base_format) {
    const uint32_t fmt = static_cast<uint32_t>(base_format);
    return fmt >= static_cast<uint32_t>(SCE_GXM_TEXTURE_BASE_FORMAT_ASTC4x4)
        && fmt <= static_cast<uint32_t>(SCE_GXM_TEXTURE_BASE_FORMAT_ASTC12x12);
}

uint32_t decompress_compressed_texture(SceGxmTextureBaseFormat fmt, void *dest, const void *data, const uint32_t width, const uint32_t height) {
    uint8_t format_id = 0;

    switch (fmt) {
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC1:
        format_id = 1;
        break;

    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC2:
        format_id = 2;
        break;

    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC3:
        format_id = 3;
        break;

    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC4:
        format_id = 4;
        break;

    case SCE_GXM_TEXTURE_BASE_FORMAT_SBC4:
        format_id = 5;
        break;

    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC5:
        format_id = 6;
        break;

    case SCE_GXM_TEXTURE_BASE_FORMAT_SBC5:
        format_id = 7;
        break;

    default:
        break;
    }

    if (format_id) {
        decompress_bc_image(width, height, static_cast<const uint8_t *>(data),
            static_cast<uint32_t *>(dest), format_id);
        return (((width + 3) / 4) * ((height + 3) / 4) * ((format_id != 1 && format_id != 4 && format_id != 5) ? 16 : 8));
    } else {
        LOG_ERROR("Trying to decompress and unswizzle unknown format {}", log_hex(fmt));
    }

    return 0;
}

void decompress_packed_float_e5m9m9m9(SceGxmTextureBaseFormat fmt, void *dest, const void *data, const uint32_t width, const uint32_t height) {
    const uint32_t *in = static_cast<const uint32_t *>(data);
    uint16_t *out = static_cast<uint16_t *>(dest);

    // SE5M9M9M9: value = mantissa * 2^(E - 15 - 9) for each channel (no implicit leading one). Every such value is
    // exactly representable as an F16, so convert with integer arithmetic.
    auto to_f16 = [](uint32_t mantissa, uint32_t exponent) -> uint16_t {
        // the value in units of the smallest F16 subnormal (2^-24)
        const uint64_t units = static_cast<uint64_t>(mantissa) << exponent;
        if (units < 1024)
            return static_cast<uint16_t>(units); // zero or subnormal
        const uint32_t msb = static_cast<uint32_t>(std::bit_width(units)) - 1; // >= 10
        const uint32_t f16_exp = msb - 9; // msb == 10 -> exponent field 1
        const uint32_t frac = static_cast<uint32_t>((units >> (msb - 10)) & 0x3FF);
        return static_cast<uint16_t>((f16_exp << 10) | frac);
    };

    for (uint32_t in_offset = 0, out_offset = 0; in_offset < width * height; ++in_offset) {
        const uint32_t packed = in[in_offset];
        const uint32_t exponent = packed >> 27;

        out[out_offset++] = to_f16((packed >> 18) & 0x1FF, exponent);
        out[out_offset++] = to_f16((packed >> 9) & 0x1FF, exponent);
        out[out_offset++] = to_f16(packed & 0x1FF, exponent);
    }
}

void convert_x8u24_to_f32(void *dest, const void *data, const uint32_t width, const uint32_t height, const SceGxmTextureFormat format) {
    const SceGxmTextureSwizzle2ModeAlt swizzle = static_cast<SceGxmTextureSwizzle2ModeAlt>(format & SCE_GXM_TEXTURE_SWIZZLE_MASK);
    // is the depth in the upper or lower 24 bits of the data?
    int shift_amount = (swizzle == SCE_GXM_TEXTURE_SWIZZLE2_DS) ? 8 : 0;
    auto dst = static_cast<float *>(dest);
    auto src = static_cast<const uint32_t *>(data);

    for (uint32_t row = 0; row < height; ++row) {
        for (uint32_t col = 0; col < width; ++col) {
            const uint32_t src_value = src[row * width + col];
            const uint32_t d24 = (src_value >> shift_amount) & ((1U << 24) - 1);
            dst[row * width + col] = static_cast<float>(d24) / ((1U << 24) - 1);
        }
    }
}

void convert_U8U3U3U2_to_U8U8U8U8(void *dest, const void *data, const uint32_t width, const uint32_t height) {
    auto dst = static_cast<uint32_t *>(dest);
    auto src = static_cast<const uint16_t *>(data);

    for (uint32_t row = 0; row < height; ++row) {
        for (uint32_t col = 0; col < width; ++col) {
            const uint32_t src_value = src[row * width + col];

            const uint8_t alpha = (src_value & 0xFF00) >> 8;
            const uint8_t red = (src_value & 0x00E0) >> 5;
            const uint8_t green = (src_value & 0x001C) >> 2;
            const uint8_t blue = (src_value & 0x0003);

            const uint32_t value = (alpha << 24) | (blue << 22) | (blue << 20) | (blue << 18) | (blue << 16) | (green << 13) | (green << 10) | ((green & 0b110) << 7) | (red << 5) | (red << 2) | (red >> 1);

            dst[row * width + col] = value;
        }
    }
}

bool is_u5u5u5u1(const SceGxmTextureFormat format) {
    if (gxm::get_base_format(format) != SCE_GXM_TEXTURE_BASE_FORMAT_U1U5U5U5)
        return false;

    switch (format & SCE_GXM_TEXTURE_SWIZZLE_MASK) {
    case SCE_GXM_TEXTURE_SWIZZLE4_RGBA:
    case SCE_GXM_TEXTURE_SWIZZLE4_BGRA:
    case SCE_GXM_TEXTURE_SWIZZLE4_RGB1:
    case SCE_GXM_TEXTURE_SWIZZLE4_BGR1:
        return true;
    default:
        return false;
    }
}

void convert_f32m_to_f32(void *dest, const void *data, const uint32_t width, const uint32_t height) {
    auto dst = static_cast<uint32_t *>(dest);
    auto src = static_cast<const uint32_t *>(data);

    for (uint32_t row = 0; row < height; ++row) {
        for (uint32_t col = 0; col < width; ++col) {
            const uint32_t src_value = src[row * width + col];
            dst[row * width + col] = src_value & 0x7FFFFFFF;
        }
    }
}

static uint16_t f10_to_f16(const uint16_t f10) {
    // f16 has a 10 bit mantissa and a 5 bit exponent
    // f10 has a 5 bit mantissa and a 5 bit exponent
    // so we just need to put the exponent in the right location, add zeros to the mantissa
    // and it should work
    // Note: I don't think this works for subnormal numbers
    const uint16_t exponent = (f10 >> 5) & 0b11111;
    const uint16_t mantissa = f10 & 0b11111;
    const uint16_t f16 = (exponent << 10) | (mantissa << 5);
    return f16;
}

void convert_u2f10f10f10_to_f16f16f16f16(void *dest, const void *data, const uint32_t width, const uint32_t height, const SceGxmTextureFormat format) {
    auto dst = static_cast<std::array<uint16_t, 4> *>(dest);
    auto src = static_cast<const uint32_t *>(data);

    // are the 2 alpha bits in the upper or lower bits of the pixel ?
    bool is_alpha_upper = (format == SCE_GXM_TEXTURE_FORMAT_U2F10F10F10_ABGR
        || format == SCE_GXM_TEXTURE_FORMAT_U2F10F10F10_ARGB
        || format == SCE_GXM_TEXTURE_FORMAT_X2F10F10F10_1BGR
        || format == SCE_GXM_TEXTURE_FORMAT_X2F10F10F10_1RGB);

    // f16 values for u2 channel
    constexpr uint16_t u2_to_f16[4] = { 0, 0x3555, 0x3955, 0x3c00 }; /*{0,1/3,2/3,1}*/

    for (uint32_t row = 0; row < height; ++row) {
        for (uint32_t col = 0; col < width; ++col) {
            uint32_t src_value = src[row * width + col];
            int dst_idx;
            // first get the 2 alpha bits
            if (is_alpha_upper) {
                dst[row * width + col][3] = u2_to_f16[(src_value >> 30)];
                dst_idx = 0;
            } else {
                dst[row * width + col][0] = u2_to_f16[(src_value & 0b11)];
                dst_idx = 1;
                src_value >>= 2;
            }

            // decode the 3 rgb components
            for (int i = 0; i < 3; i++) {
                const uint16_t comp = src_value & ((1 << 10) - 1);
                src_value >>= 10;
                dst[row * width + col][dst_idx++] = f10_to_f16(comp);
            }
        }
    }
}

// Based on this: http://xen.firefly.nu/up/rearrange.c.html
// https://fgiesen.wordpress.com/2009/12/13/decoding-morton-codes/
// Thanks daniel from GXTConvert finding this out first

// Inverse of Part1By1 - "delete" all odd-indexed bits
static uint32_t compact_one_by_one(uint32_t x) {
    x &= 0x55555555; // x = -f-e -d-c -b-a -9-8 -7-6 -5-4 -3-2 -1-0
    x = (x ^ (x >> 1)) & 0x33333333; // x = --fe --dc --ba --98 --76 --54 --32 --10
    x = (x ^ (x >> 2)) & 0x0f0f0f0f; // x = ---- fedc ---- ba98 ---- 7654 ---- 3210
    x = (x ^ (x >> 4)) & 0x00ff00ff; // x = ---- ---- fedc ba98 ---- ---- 7654 3210
    x = (x ^ (x >> 8)) & 0x0000ffff; // x = ---- ---- ---- ---- fedc ba98 7654 3210
    return x;
}

uint32_t decode_morton2_y(uint32_t code) {
    return compact_one_by_one(code >> 0);
}

uint32_t decode_morton2_x(uint32_t code) {
    return compact_one_by_one(code >> 1);
}

static uint32_t Part1By1(uint32_t x) {
    x &= 0x0000ffff; // x = ---- ---- ---- ---- fedc ba98 7654 3210
    x = (x ^ (x << 8)) & 0x00ff00ff; // x = ---- ---- fedc ba98 ---- ---- 7654 3210
    x = (x ^ (x << 4)) & 0x0f0f0f0f; // x = ---- fedc ---- ba98 ---- 7654 ---- 3210
    x = (x ^ (x << 2)) & 0x33333333; // x = --fe --dc --ba --98 --76 --54 --32 --10
    x = (x ^ (x << 1)) & 0x55555555; // x = -f-e -d-c -b-a -9-8 -7-6 -5-4 -3-2 -1-0
    return x;
}

uint32_t encode_morton(uint16_t x, uint16_t y, uint16_t width, uint16_t height) {
    assert((width & (width - 1)) == 0);
    assert((height & (height - 1)) == 0);

    // assuming width < height:
    // xxxxxxx yyyy
    uint16_t min = std::min(width, height);
    uint32_t k = std::bit_width(min) - 1;
    // upper unswizzled bits
    // xxx--------
    uint32_t result = static_cast<uint32_t>((x >> k) | (y >> k)) << 2 * k;
    // xxxx-x-x-x-
    result |= (Part1By1(x & (min - 1)) << 1);
    // xxxxyxyxyxy
    result |= Part1By1(y & (min - 1));
    return result;
}

void swizzled_texture_to_linear_texture(uint8_t *dest, const uint8_t *src, uint16_t width, uint16_t height, uint8_t bits_per_pixel) {
    if (bits_per_pixel % 8 != 0) {
        // Don't support yet
        return;
    }

    uint8_t bytes_per_pixel = (bits_per_pixel + 7) >> 3;
    uint32_t min = std::min(width, height);
    uint32_t k = std::bit_width(min) - 1;

    for (uint32_t i = 0; i < width * static_cast<uint32_t>(height); i++) {
        uint32_t x = decode_morton2_x(i) & (min - 1);
        uint32_t y = decode_morton2_y(i) & (min - 1);
        uint32_t upper_bits = (i >> (2 * k)) << k;
        if (width >= height) {
            x |= upper_bits;
        } else {
            y |= upper_bits;
        }

        memcpy(dest + (y * width + x) * bytes_per_pixel, src + i * bytes_per_pixel, bytes_per_pixel);
    }
}

void tiled_texture_to_linear_texture(uint8_t *dest, const uint8_t *src, uint16_t width, uint16_t height, uint8_t bits_per_pixel) {
    // 32x32 block is assembled to tiled.
    if (bits_per_pixel % 8 != 0) {
        // Don't support yet
        return;
    }

    const uint32_t bpp = bits_per_pixel >> 3;
    const uint32_t width_in_tiles = (width + 31) >> 5;

    for (uint16_t y = 0; y < height; y++) {
        for (uint16_t x = 0; x < width; x++) {
            // Calculate texel address in tile
            const uint32_t texel_offset_in_tile = (x & 0b11111) | ((y & 0b11111) << 5);
            const uint32_t tile_address = (x >> 5) + width_in_tiles * (y >> 5);

            const uint32_t offset = ((tile_address << 10) | (texel_offset_in_tile)) * bpp;

            // Make scanline
            memcpy(dest + ((y * width) + x) * bpp, src + offset, bpp);
        }
    }
}

uint32_t get_compressed_size(SceGxmTextureBaseFormat base_format, uint32_t width, uint32_t height) {
    switch (base_format) {
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC1:
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC4:
    case SCE_GXM_TEXTURE_BASE_FORMAT_SBC4:
        return ((width + 3) / 4) * ((height + 3) / 4) * 8;
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC2:
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC3:
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC5:
    case SCE_GXM_TEXTURE_BASE_FORMAT_SBC5:
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC6H:
    case SCE_GXM_TEXTURE_BASE_FORMAT_SBC6H:
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC7:
        return ((width + 3) / 4) * ((height + 3) / 4) * 16;

        // each ASTC block is always 128 bits (16 bytes)
#define ASTC_FMT(b_x, b_y)                              \
    case SCE_GXM_TEXTURE_BASE_FORMAT_ASTC##b_x##x##b_y: \
        return ((width + b_x - 1) / b_x) * ((height + b_y - 1) / b_y) * 16;

#include "astc_formats.inc"
#undef ASTC_FMT

    default:
        LOG_ERROR("Invalid block compressed texture format: {}", fmt::underlying(base_format));
        return 0;
    }
}


} // namespace renderer::texture
