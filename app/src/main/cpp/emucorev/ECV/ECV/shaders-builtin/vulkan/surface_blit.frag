// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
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

// Draw replacement of vkCmdBlitImage for formats without the blit features (surface_cache.cpp, blit_or_copy).
// Same sample positions as the blit (Vulkan spec "Image Blits"): destination texel centre i + 0.5, relative to
// dstOffsets[0], scaled by srcExtent / dstExtent, plus srcOffsets[0]. NEAREST takes the texel floor(u) clamped to
// the image (clamp to edge), LINEAR is the sampler's bilinear filter at u with clamp to edge.
// Variants: OUT_FLOAT (unorm/snorm/float/srgb), OUT_UINT, OUT_SINT; the numeric type of the source and the
// destination must agree, as for the blit.
#version 450

layout(push_constant) uniform PushConstants {
    vec2 src_origin;   // srcOffsets[0]
    vec2 src_per_dst;  // (srcOffsets[1] - srcOffsets[0]) / (dstOffsets[1] - dstOffsets[0])
    vec2 dst_origin;   // dstOffsets[0]
    vec2 inv_src_size; // 1 / source image extent (normalised coordinates of the linear path)
    ivec2 src_max;     // source image extent - 1
    int linear;        // 1 = VK_FILTER_LINEAR
} pc;

#if defined(OUT_UINT)
layout(set = 0, binding = 0) uniform usampler2D src;
layout(location = 0) out uvec4 color;
#elif defined(OUT_SINT)
layout(set = 0, binding = 0) uniform isampler2D src;
layout(location = 0) out ivec4 color;
#else
layout(set = 0, binding = 0) uniform sampler2D src;
layout(location = 0) out vec4 color;
#endif

void main() {
    const vec2 u = pc.src_origin + (gl_FragCoord.xy - pc.dst_origin) * pc.src_per_dst;
#if !defined(OUT_UINT) && !defined(OUT_SINT)
    if (pc.linear != 0) {
        color = textureLod(src, u * pc.inv_src_size, 0.0);
        return;
    }
#endif
    color = texelFetch(src, clamp(ivec2(floor(u)), ivec2(0), pc.src_max), 0);
}
