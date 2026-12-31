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

#pragma once

#include <gxm/types.h>

#include <vector>

namespace shader {

// Hints given while compiling the shader
// For example, the gxp shader knows at runtime the swizzle of the color surface
// or the format / number of components of the sampled images, but we can't
struct Hints {
    // used when symbols are stripped
    // also used when scaled attribute formats are not supported and conversion must be done in the shader
    const std::vector<SceGxmVertexAttribute> *attributes;
    // the streams of the vertex program (stride, index source). Set only where the vertex shader pulls misaligned attributes from guest
    // memory itself (Vulkan with memory mapping, see shader/vertex_pull.h): the attributes with vertex_attribute_is_pulled() are then
    // read by the shader instead of the vertex input. nullptr: every attribute comes from the vertex input
    const std::vector<SceGxmVertexStream> *vertex_streams = nullptr;
    // The vertex program as a compute shader, for its stores alone (a GPU whose vertex stage cannot write memory): it reads the index and
    // all attributes itself (vertex_streams is set), nothing of its outputs is kept
    bool vertices_computed = false;
    // color format of the surface, used when the GPU does not support features.support_unknown_format
    // I'm asking for the format instead of the base format as the swizzle might be used in future updates for surfaces with only 1 or 2 components
    SceGxmColorFormat color_format;

    // we need to have the texture formats of the sampled textures in two cases:
    // - when doing dependent texture queries with unknown format we need to know the format
    // - when sampling, we need to know the component count of a texture
    SceGxmTextureFormat vertex_textures[SCE_GXM_MAX_TEXTURE_UNITS];
    SceGxmTextureFormat fragment_textures[SCE_GXM_MAX_TEXTURE_UNITS];

    // The F16 raw alias is input attachment1 on Vulkan subpass fetch.
    bool raw_color_attachment_input = false;

    // B140: the colour attachment is multisampled and the fetching shader runs once per sample: the input attachments are multisampled and
    // read at gl_SampleID (Vulkan subpass fetch only)
    bool ms_color_input = false;

    // Fetch multiply lift (shader/fetch_lift.h): the fetched colour reads as 1.0, so the program outputs the factor it would have scaled
    // the colour by; the pipeline blends dst * src instead (Vulkan subpass fetch only). No input attachment is declared.
    bool fetch_as_one = false;

    // The program adds something to the colour (shader/fetch_add.h): the fetched colour reads as 0 and the pipeline adds the old one. No input
    // attachment is declared.
    bool fetch_as_zero = false;

    // The program does an ordinary blend by itself (shader/fetch_blend.h): it outputs the colour to add and the factor of the old one as two
    // sources of the attachment, and the pipeline blends them. No input attachment is declared.
    bool fetch_as_blend = false;

    // With fetch_as_blend: nobody has proven the bounds of the two sources, so the program tells the renderer when a fragment leaves them
    // (RenderFragUniformBlock::watch_address)
    bool fetch_watched = false;

    // With fetch_as_blend, for a half float surface: the factor of the old colour is derived from the program (make_fetch_slope)
    bool fetch_slope = false;

    // The draw samples a texture that is a view of a surface of another scale or format: the module carries the corrections for it
    // (SAMPLER_CASTS_SPECIALIZATION_ID). Few draws do, and the corrections are a quarter of a module.
    bool sampler_casts = false;

    // Vulkan must not statically declare inputs absent from the paired vertex
    // shader, even when a runtime iterator mask selects their fallback value.
    uint32_t vertex_output_mask = 0xFFFFFFFFu;
};

} // namespace shader
