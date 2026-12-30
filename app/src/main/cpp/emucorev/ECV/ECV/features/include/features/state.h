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

struct FeatureState {
    bool support_shader_interlock = false; ///< First option for blending. Using this with ordered execution mode.
    bool support_texture_barrier = false; ///< Second option for blending. Slower but work on 3 vendors.
    bool direct_fragcolor = false;
    bool split_fbfetch_between_draws = false; ///< Subpass-input fetch: end the render pass instance between two consecutive fetching draws. Decided by the start-up self-test (gpu_caps_selftest.h), true when the test fails or cannot run.
    bool serialize_fbfetch_primitives = false; ///< Subpass-input fetch without in-draw order: a fetching draw is issued one primitive at a time with the self-dependency between them. Decided by the one-draw run of the start-up self-test (overlapping primitives inside one draw), true when it fails or cannot run.
    bool support_get_texture_sub_image = false;
    bool preserve_f16_nan_as_u16 = false; ///< Emit store of 4xU16 to draw buffer 1. This buffer is expected to be U16U16U16U16, which can be casted to F16F16F16F16. This is to preserve some drivers's behaviour of casting NaN to default value when store in framebuffer, not keeping its original value.
    bool support_unknown_format = false;
    bool support_rgb_attributes = true; ///< Do the GPU supports RGB (3 components) vertex attribute? If not (AMD GPU), some modifications must be applied to the renderer and the shader recompiler
    bool use_mask_bit = false; ///< Is the mask bit (1 per sample) emulated ? It is only used in homebrews afaik
    bool support_vertex_stores = true; ///< vertexPipelineStoresAndAtomics: a vertex program may store to guest buffers (without it the store is dropped)
    bool support_fragment_stores = true; ///< fragmentStoresAndAtomics: same for a fragment program
    bool enable_memory_mapping = false; ///< Is the host GPU memory directly mapped with gxm memory?
    bool draw_constants = false; ///< With memory mapping: what a program reads at fixed places of its uniform buffers comes with the draw in the render info block (shader/draw_constants.h)
    bool support_scaled_attribute_formats = true; // can we pass integer to the shader and read them as floats? This is not supported on some Android GPUs
    bool gpu_sync_signal = true; ///< GPU sync objects are signalled from GPU completion (high accuracy), else when the command is processed
    bool support_clip_distance = false; ///< Clip in depth what the Vita clips (behind the eye, z < -w, z > w) via gl_ClipDistance, needed because depth clamp disables z-clipping
    bool support_gxm_clip_planes = false; ///< Route a vertex program's own CLIP0..7 outputs into gl_ClipDistance instead of dropping them
    bool preserve_float_nan = false; ///< The device can run shaders with SignedZeroInfNanPreserve for 32-bit floats. A program that tests for NaN (OpIsNan: the exp(NaN) = 1 rule, F16 packing) declares it, else a driver may assume no NaN exists and fold the test away

    bool half_arithmetic = false; ///< The device computes with 16-bit floats (shaderFloat16): F16 instructions run on the halves themselves instead of widening, computing and packing again
    bool preserve_half_nan = false; ///< preserve_float_nan for 16-bit floats

    // the vertex programs that store run as compute shaders as well (scene.cpp compute_vertices)
    bool compute_vertex_stores() const {
        return enable_memory_mapping && !support_vertex_stores;
    }

    bool is_programmable_blending_supported() const {
        return support_shader_interlock || support_texture_barrier || direct_fragcolor;
    }

    bool is_programmable_blending_need_to_bind_color_attachment() const {
        return (support_texture_barrier || support_shader_interlock) && !direct_fragcolor;
    }

    bool should_use_shader_interlock() const {
        return support_shader_interlock && !direct_fragcolor;
    }

    bool should_use_texture_barrier() const {
        return support_texture_barrier && !support_shader_interlock && !direct_fragcolor;
    }
};
