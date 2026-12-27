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

#pragma once

#include <gxm/ring_reuse.h>
#include <gxm/types.h>
#include <renderer/commands.h>
#include <renderer/gxm_types.h>
#include <shader/draw_constants.h>
#include <shader/spirv_recompiler.h>
#include <shader/usse_program_analyzer.h>
#include <util/hash.h>

#include <array>
#include <atomic>
#include <bitset>
#include <map>
#include <memory>
#include <vector>

static constexpr auto DEFAULT_RES_WIDTH = 960;
static constexpr auto DEFAULT_RES_HEIGHT = 544;

struct SceGxmProgram;

using UniformBufferSizes = std::array<std::uint32_t, 15>;

namespace renderer {

// State types
typedef std::map<Sha256Hash, const SceGxmProgram *> GXPPtrMap;

struct UniformSetRequest {
    const SceGxmProgramParameter *parameter;
    const void *data;
};

enum class GXMState : std::uint16_t {
    RegionClip,
    Program,
    Viewport,
    DepthBias,
    DepthFunc,
    DepthWriteEnable,
    PolygonMode,
    PointLineWidth,
    StencilFunc,
    Texture,
    StencilRef,
    VertexStream,
    TwoSided,
    CullMode,
    UniformBuffer,
    FragmentProgramEnable,
    VisibilityBuffer,
    VisibilityIndex,
    VisibilityIndexBack,
    // sceGxmSetWClampEnable / SetWClampValue / SetWBufferEnable / Set{Front,Back}LineFillLastPixelEnable: uint8 w_clamp,
    // uint8 w_buffer, uint8 front_line_fill_last_pixel, uint8 back_line_fill_last_pixel, float w_clamp_value
    MteControl,
    TotalState
};

struct RenderTarget;

struct GXMStreamInfo {
    Ptr<const uint8_t> data = Ptr<const uint8_t>(0);
    size_t size = 0;
};

// We separate the following two parts of the stencil state because the first is part of the pipeline creation
// while the second is dynamic
struct GxmStencilStateOp {
    SceGxmStencilFunc func = SCE_GXM_STENCIL_FUNC_ALWAYS;
    SceGxmStencilOp stencil_fail = SCE_GXM_STENCIL_OP_KEEP;
    SceGxmStencilOp depth_fail = SCE_GXM_STENCIL_OP_KEEP;
    SceGxmStencilOp depth_pass = SCE_GXM_STENCIL_OP_KEEP;
    bool operator==(const GxmStencilStateOp &) const = default;
};

struct GxmStencilStateValues {
    uint8_t compare_mask = 0xff; // TODO What's the default value?
    uint8_t write_mask = 0xff; // TODO What's the default value?
    uint8_t ref = 0; // TODO What's the default value?
};

// we hash the first part of this state as a key for the pipeline cache in vulkan
struct GxmRecordState {
    Sha256Hash vertex_program_hash;
    Sha256Hash fragment_program_hash;

    SceGxmColorBaseFormat color_base_format;

    SceGxmCullMode cull_mode = SCE_GXM_CULL_NONE;
    SceGxmTwoSidedMode two_sided = SCE_GXM_TWO_SIDED_DISABLED;
    SceGxmRegionClipMode region_clip_mode = SCE_GXM_REGION_CLIP_OUTSIDE;
    SceGxmPolygonMode front_polygon_mode = SCE_GXM_POLYGON_MODE_TRIANGLE_FILL;
    SceGxmPolygonMode back_polygon_mode = SCE_GXM_POLYGON_MODE_TRIANGLE_FILL;

    GxmStencilStateOp front_stencil_state_op;
    GxmStencilStateOp back_stencil_state_op;

    SceGxmDepthFunc front_depth_func = SCE_GXM_DEPTH_FUNC_LESS_EQUAL;
    SceGxmDepthFunc back_depth_func = SCE_GXM_DEPTH_FUNC_LESS_EQUAL;

    SceGxmDepthWriteMode front_depth_write_mode = SCE_GXM_DEPTH_WRITE_ENABLED;
    SceGxmDepthWriteMode back_depth_write_mode = SCE_GXM_DEPTH_WRITE_ENABLED;

    SceGxmFragmentProgramMode front_side_fragment_program_mode = SCE_GXM_FRAGMENT_PROGRAM_ENABLED;
    SceGxmFragmentProgramMode back_side_fragment_program_mode = SCE_GXM_FRAGMENT_PROGRAM_ENABLED;

    bool is_maskupdate = false;
    bool is_gamma_corrected = false;
    // Vulkan: the draw is tested against the scene's mask (a mask update program changed it, or the background mask is clear)
    bool mask_test = false;
    // MTE control of the context (sceGxmSetWClampEnable) and the line fill last pixel modes. The W clamp
    // is on after sceGxmCreateContext (libgxm 3.74 0x8100ecf4: control word 0x8000), so the record keeps its inverse.
    bool w_clamp_off = false;
    // Vulkan: the viewport of the draw needs the depth clamp of the rasteriser (depth_window.h depth_clamp_needed)
    bool depth_clamp = false;
    bool front_line_fill_last_pixel = false;
    bool back_line_fill_last_pixel = false;

    // Vulkan: a texture of the draw needs the cast corrections of the fragment shader (SAMPLER_CASTS_SPECIALIZATION_ID)
    bool sampler_casts = false;

    // Do not put any state not used for the Vulkan pipeline creation before vertex_streams
    std::array<GXMStreamInfo, SCE_GXM_MAX_VERTEX_STREAMS> vertex_streams;

    // Programs.
    Ptr<SceGxmFragmentProgram> fragment_program;
    Ptr<SceGxmVertexProgram> vertex_program;

    SceGxmColorSurface color_surface;
    SceGxmDepthStencilSurface depth_stencil_surface;

    bool viewport_flat = false;
    std::array<float, 4> viewport_flip = { 1.0f, 1.0f, 1.0f, 1.0f };
    float z_offset = 0.5f;
    float z_scale = 0.5f;

    GxmStencilStateValues front_stencil_state_values;
    GxmStencilStateValues back_stencil_state_values;

    uint32_t line_width = 1;

    int depth_bias_unit = 0;
    int depth_bias_slope = 0;

    SceIVector2 region_clip_min;
    SceIVector2 region_clip_max;

    float writing_mask = 0.0f;
};

struct Context {
    RenderTarget *current_render_target{};
    GxmRecordState record;
    // W clamp value of the context (sceGxmSetWClampValue); libgxm 3.74 initialises it to 0x3727C5AC (1e-5, 0x8100ecf4)
    float w_clamp_value = 1e-5f;

    CommandList command_list;
    CommandAllocFunc alloc_func;
    CommandFreeFunc free_func;

    int render_finish_status = 0;
    int notification_finish_status = 0;

    Sha256Hash last_draw_fragment_program_hash;
    Sha256Hash last_draw_vertex_program_hash;

    std::map<int, std::vector<uint8_t>> ubo_data;

    shader::Hints shader_hints;

    // sceGxmSetYuvProfile state [program type: 0 = vertex, 1 = fragment][CSC slot]. Resolved when a YUV texture is
    // bound (set_texture), the profile travels in the command data so replay and save states stay consistent.
    uint8_t yuv_profile[2][2] = { { 0, 2 }, { 0, 2 } }; // yuv::default_profile

    // Highest default-uniform-ring segment (gxm/ring_reuse.h) of this immediate context whose bytes the GPU no longer reads: set when
    // the segment is recorded without memory mapping (uniforms copied per draw), after the GPU completed it with memory mapping (the
    // GPU reads guest memory or its per-address double-buffer mirror when it executes). Shared so a pending completion outlives the context.
    std::shared_ptr<gxm::RingRelease> ring_release = std::make_shared<gxm::RingRelease>();

    virtual ~Context() = default;
};

typedef std::bitset<SCE_GXM_MAX_TEXTURE_UNITS> TextureInfo;

struct ShaderProgram {
    // Host-only ownership: guest wrappers keep their original Ptr and ABI size.
    std::shared_ptr<const std::vector<uint8_t>> program_source;
    Sha256Hash hash;
    UniformBufferSizes uniform_buffer_sizes; // Size of the buffer in 4-bytes unit
    UniformBufferSizes uniform_buffer_data_offsets; // Offset of the buffer in 4-bytes unit
    size_t max_total_uniform_buffer_storage;
    uint32_t dynamic_uniform_buffers = 0;
    // what the draw brings of the uniform buffers in the info block (size 0: nothing, the shader reads memory)
    shader::DrawConstants constants;
    // the program writes to memory through its uniform buffers
    bool stores_buffers = false;
    uint16_t buffer_count; // max buffer index used by the shader + 1

    uint16_t texture_count; // max texture index used by the shader + 1
    TextureInfo textures_used; // textures_used[i] is true if and only if the i-th texture is used by the shader
};

// short form of a program hash
inline uint64_t program_hash_id(const Sha256Hash &hash) {
    uint64_t id;
    std::memcpy(&id, hash.data(), sizeof(id));
    return id;
}

struct FragmentProgram : ShaderProgram {
    // Locations read by this fragment shader (bits 0..13), computed from vertex_varyings() once.
    uint32_t varying_input_mask = 0xFFFFFFFFu;
    // Units whose texture format reaches the shader (shader/hint_use.h): the same program has another module per format there.
    uint32_t format_type_units = 0;
    uint32_t format_count_units = 0;
    uint32_t format_range_units = 0;
    // What the game said at creation: the output register format, and the hash of the vertex GXP it goes with (0: not given)
    SceGxmOutputRegisterFormat output_format = SCE_GXM_OUTPUT_REGISTER_FORMAT_DECLARED;
    uint64_t vertex_gxp_hash = 0;
};

namespace vulkan {
struct VertexStreamLayout;
struct VertexInputDynamicCache;
} // namespace vulkan

struct VertexProgram : ShaderProgram {
    shader::usse::AttributeInformationMap attribute_infos;
    uint32_t varying_location_mask = 0xFFFFFFFFu; // (0xFFFFFFFF = not yet computed)
    // Vulkan: per-program vertex stream layout (scene.cpp), built on the first draw instead of on every draw
    std::shared_ptr<const vulkan::VertexStreamLayout> stream_layout;
    // Vulkan VK_EXT_vertex_input_dynamic_state: hash of SPIR-V-visible attributes only (ignores stride/offset permutations)
    uint64_t vids_shader_key = 0;
    bool vids_shader_key_ready = false;
    std::shared_ptr<const vulkan::VertexInputDynamicCache> vids_cache;
};

struct ShadersHash {
    Sha256Hash frag;
    Sha256Hash vert;
};

struct RenderTarget {
    int holder;
    SceGxmMultisampleMode multisample_mode;
    bool has_macroblock_sync;
    uint16_t macroblock_width;
    uint16_t macroblock_height;
    virtual ~RenderTarget() = default;
};

} // namespace renderer
