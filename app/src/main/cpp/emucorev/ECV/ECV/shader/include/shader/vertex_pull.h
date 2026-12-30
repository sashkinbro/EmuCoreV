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

#include <cstdint>
#include <vector>

namespace shader {

// The PS Vita GPU reads vertices straight from memory with any stride, offset and alignment. Vulkan vertex fetch requires every
// attribute address (binding offset + stride * vertex + attribute offset) to be a multiple of the component size, and Mali reads wrong
// data when it is not. An attribute that breaks the rule is not fetched by the pipeline: the vertex shader reads its bytes from the
// guest memory itself (Vulkan with memory mapping, i.e. buffer device addresses). The renderer (pipeline vertex input, per-draw stream
// addresses) and the shader translator use this one predicate.
// bytes of one component of a vertex attribute format (the same as gxm::attribute_format_size, here without the gxm library)
inline uint32_t vertex_attribute_component_size(SceGxmAttributeFormat format) {
    switch (format) {
    case SCE_GXM_ATTRIBUTE_FORMAT_U8:
    case SCE_GXM_ATTRIBUTE_FORMAT_S8:
    case SCE_GXM_ATTRIBUTE_FORMAT_U8N:
    case SCE_GXM_ATTRIBUTE_FORMAT_S8N:
        return 1;
    case SCE_GXM_ATTRIBUTE_FORMAT_U16:
    case SCE_GXM_ATTRIBUTE_FORMAT_S16:
    case SCE_GXM_ATTRIBUTE_FORMAT_U16N:
    case SCE_GXM_ATTRIBUTE_FORMAT_S16N:
    case SCE_GXM_ATTRIBUTE_FORMAT_F16:
        return 2;
    default:
        return 4;
    }
}

// the stream is indexed by the instance, not by the vertex (the Vulkan instance input rate)
inline bool vertex_stream_is_instanced(const SceGxmVertexStream &stream) {
    return stream.indexSource == SCE_GXM_INDEX_SOURCE_EACH_INSTANCE_16BIT || stream.indexSource == SCE_GXM_INDEX_SOURCE_EACH_INSTANCE_32BIT;
}

inline bool vertex_attribute_is_pulled(const SceGxmVertexAttribute &attribute, const SceGxmVertexStream &stream) {
    const uint32_t component_size = vertex_attribute_component_size(static_cast<SceGxmAttributeFormat>(attribute.format));
    return component_size > 1 && (stream.stride % component_size != 0 || attribute.offset % component_size != 0);
}

inline bool vertex_attribute_is_pulled(const SceGxmVertexAttribute &attribute, const std::vector<SceGxmVertexStream> &streams) {
    return attribute.streamIndex < streams.size() && vertex_attribute_is_pulled(attribute, streams[attribute.streamIndex]);
}

// The vertex program as a compute shader (Hints::vertices_computed): one invocation computes the vertex of one index. Its push constants:
struct ComputedVerticesConstants {
    uint64_t indices = 0; // device address, a multiple of 2
    uint32_t index_count = 0; // of one instance
    uint32_t wide = 0; // 32-bit indices
    uint32_t first = 0, end = 0; // the invocations of the whole draw (all instances one behind the other) that this dispatch computes
};
static_assert(sizeof(ComputedVerticesConstants) == 24);
inline constexpr uint32_t COMPUTED_VERTICES_GROUP = 64; // invocations of a workgroup

} // namespace shader
