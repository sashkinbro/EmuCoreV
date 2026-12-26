#pragma once

#include <gxm/types.h>
#include <shader/draw_constants.h>
#include <util/align.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <utility>

namespace shader {

struct RenderVertUniformBlock {
    std::array<float, 4> viewport_flip;
    float viewport_flag;
    float screen_width;
    float screen_height;
    float z_offset;
    float z_scale;
    // size of the points of a program that writes no PSIZE (the point width register)
    float point_size;
    // W clamp of the context (sceGxmSetWClampEnable / SetWClampValue): vertices with W below it are clipped; 0 when disabled
    float w_clamp;
};

// used internally to identify the field by the shader recompiler
// it is put next to the RenderVertUniformBlock so we don't forget to update both fields every time
enum VertUniformFieldId : uint32_t {
    VERT_UNIFORM_viewport_flip,
    VERT_UNIFORM_viewport_flag,
    VERT_UNIFORM_screen_width,
    VERT_UNIFORM_screen_height,
    VERT_UNIFORM_z_offset,
    VERT_UNIFORM_z_scale,
    VERT_UNIFORM_point_size,
    VERT_UNIFORM_w_clamp
};

struct RenderFragUniformBlock {
    float back_disabled = 0.0f;
    float front_disabled = 0.0f;
    float writing_mask = 0.0f;
    float use_raw_image = 0.0f;
    float res_multiplier = 1.0f;
    float cast_sampler_mask = 0.0f;
    float cast_phase_mask = 0.0f;
    float inv_frag_width = 1.0f;
    float inv_frag_height = 1.0f;
    float raw_cast_mask = 0.0f;
    // 1 when the colour surface has its dither bit set (only read by shaders writing a surface with less than 8 bits per channel)
    float dither_enabled = 0.0f;
    // point sprite coordinates by the polygon mode (raster_model.h point_uv): 1 when they run over the point, 1 when v runs from 1 to 0
    float point_uv_runs = 0.0f;
    float point_flip_v = 0.0f;
    // for the programs that watch their own blend (shader/fetch_blend.h): the written channels and the word they report to
    uint32_t watch_mask = 0;
    uint32_t watch_address[2] = {};
    // the extended members that follow must start 16 byte aligned (uniform buffer layout of the arrays): keep sizeof a multiple of 16
};
static_assert(offsetof(RenderFragUniformBlock, watch_mask) == 52 && offsetof(RenderFragUniformBlock, watch_address) == 56, "fetch_blend.cpp reads them there");
static_assert(sizeof(RenderFragUniformBlock) % 16 == 0, "RenderFragUniformBlock must stay a multiple of 16 bytes");

enum FragUniformFieldId : uint32_t {
    FRAG_UNIFORM_back_disabled,
    FRAG_UNIFORM_front_disabled,
    FRAG_UNIFORM_writing_mask,
    FRAG_UNIFORM_use_raw_image,
    FRAG_UNIFORM_res_multiplier,
    FRAG_UNIFORM_cast_sampler_mask,
    FRAG_UNIFORM_cast_phase_mask,
    FRAG_UNIFORM_inv_frag_width,
    FRAG_UNIFORM_inv_frag_height,
    FRAG_UNIFORM_raw_cast_mask,
    FRAG_UNIFORM_dither_enabled,
    FRAG_UNIFORM_point_uv_runs,
    FRAG_UNIFORM_point_flip_v,
    FRAG_UNIFORM_count // all of them are floats
};

template <typename T>
struct UniformBlockExtended {
    T base_block;

    uint64_t buffer_addresses[SCE_GXM_REAL_MAX_UNIFORM_BUFFER] = {};
    bool changed = false;
    uint16_t buffer_count = 0;

    // The draw's constants (shader/draw_constants.h), a vec4 array behind the addresses
    alignas(16) uint8_t constants[MAX_DRAW_CONSTANTS] = {};
    uint32_t constants_size = 0;

    void set_constants_size(uint32_t size) {
        if (size != constants_size) {
            changed = true;
            constants_size = size;
        }
    }

    void set_constants(uint32_t offset, const void *data, uint32_t size) {
        if (memcmp(constants + offset, data, size) != 0) {
            changed = true;
            memcpy(constants + offset, data, size);
        }
    }

    void clear_constants(uint32_t offset, uint32_t size) {
        const auto begin = constants + offset, end = begin + size;
        if (std::any_of(begin, end, [](uint8_t byte) { return byte != 0; })) {
            changed = true;
            std::fill(begin, end, uint8_t{ 0 });
        }
    }

    static constexpr uint32_t get_constants_offset(uint16_t buffer_count) {
        return align(get_size(buffer_count), 16);
    }

    void set_buffer_count(uint16_t new_buffer_count) {
        if (new_buffer_count == buffer_count)
            return;

        changed = true;
        buffer_count = new_buffer_count;
    }

    void set_buffer_address(int idx, uint64_t buffer_address) {
        if (buffer_addresses[idx] != buffer_address) {
            changed = true;
            buffer_addresses[idx] = buffer_address;
        }
    }

    static constexpr uint32_t get_buffer_addresses_offset(uint16_t buffer_count) {
        return align(sizeof(T), 8);
    }

    uint16_t cast_sampler_bits = 0;
    uint16_t cast_phase_bits = 0;
    uint16_t raw_cast_bits = 0;

    void set_raw_cast_bit(int idx, bool is_raw) {
        const uint16_t bit = uint16_t(1u << idx);
        const uint16_t new_bits = is_raw ? (raw_cast_bits | bit) : (raw_cast_bits & ~bit);
        if (new_bits != raw_cast_bits) {
            changed = true;
            raw_cast_bits = new_bits;
        }
    }

    void set_cast_sampler_bit(int idx, bool is_cast, bool phase_hi) {
        const uint16_t bit = uint16_t(1u << idx);
        const uint16_t new_bits = is_cast ? (cast_sampler_bits | bit) : (cast_sampler_bits & ~bit);
        const uint16_t new_phase = (is_cast && phase_hi) ? (cast_phase_bits | bit) : (cast_phase_bits & ~bit);
        if (new_bits != cast_sampler_bits || new_phase != cast_phase_bits) {
            changed = true;
            cast_sampler_bits = new_bits;
            cast_phase_bits = new_phase;
        }
    }

    static constexpr uint32_t get_size(const uint16_t buffer_count, const uint32_t constants_size = 0) {
        uint32_t size = align(sizeof(T), 8);
        size += buffer_count * sizeof(uint64_t);
        return constants_size == 0 ? size : align(size, 16) + constants_size;
    }

    uint32_t get_size() {
        return get_size(buffer_count, constants_size);
    }

    static constexpr uint32_t get_max_size() {
        return get_size(SCE_GXM_REAL_MAX_UNIFORM_BUFFER, MAX_DRAW_CONSTANTS);
    }

    void copy_to(uint8_t *buffer) {
        memcpy(buffer, &base_block, sizeof(T));
        memcpy(buffer + get_buffer_addresses_offset(buffer_count), buffer_addresses, buffer_count * sizeof(uint64_t));
        if (constants_size != 0)
            memcpy(buffer + get_constants_offset(buffer_count), constants, constants_size);

        changed = false;
    }
};

typedef UniformBlockExtended<RenderFragUniformBlock> RenderFragUniformBlockExtended;

// A vertex stream the vertex shader reads from guest memory itself (vertex pulling, shader/vertex_pull.h): its device address and the
// number of bytes that can be read from it. Declared as uvec4 in the shader (std layout, 16 bytes each).
struct VertexStreamInfo {
    uint32_t address_low = 0;
    uint32_t address_high = 0;
    uint32_t limit = 0;
    uint32_t reserved = 0;
};
static_assert(sizeof(VertexStreamInfo) == 16, "VertexStreamInfo is a uvec4 in the shader");

// The vertex render info block: the base block, buffer_addresses[buffer_count], the constants, then stream_info[] at a 16 byte aligned offset
struct RenderVertUniformBlockExtended : UniformBlockExtended<RenderVertUniformBlock> {
    using Base = UniformBlockExtended<RenderVertUniformBlock>;

    std::array<VertexStreamInfo, SCE_GXM_MAX_VERTEX_STREAMS> stream_info = {};
    // slots of stream_info[] that were ever set (the highest pulled stream + 1): the part of the array that is written to the buffer
    uint32_t stream_info_count = 0;

    void set_stream_info(uint32_t idx, uint64_t address, uint32_t limit) {
        const VertexStreamInfo info{ static_cast<uint32_t>(address), static_cast<uint32_t>(address >> 32), limit, 0 };
        if (stream_info[idx].address_low != info.address_low || stream_info[idx].address_high != info.address_high || stream_info[idx].limit != limit) {
            changed = true;
            stream_info[idx] = info;
        }
        if (idx >= stream_info_count) {
            changed = true;
            stream_info_count = idx + 1;
        }
    }

    static constexpr uint32_t get_stream_info_offset(uint16_t buffer_count, uint32_t constants_size = 0) {
        return align(Base::get_size(buffer_count, constants_size), 16);
    }

    static constexpr uint32_t get_size(uint16_t buffer_count, uint32_t stream_count, uint32_t constants_size = 0) {
        return stream_count == 0 ? Base::get_size(buffer_count, constants_size) : get_stream_info_offset(buffer_count, constants_size) + stream_count * sizeof(VertexStreamInfo);
    }

    uint32_t get_size() {
        return get_size(buffer_count, stream_info_count, constants_size);
    }

    static constexpr uint32_t get_max_size() {
        return get_size(SCE_GXM_REAL_MAX_UNIFORM_BUFFER, SCE_GXM_MAX_VERTEX_STREAMS, MAX_DRAW_CONSTANTS);
    }

    void copy_to(uint8_t *buffer) {
        Base::copy_to(buffer);
        if (stream_info_count != 0)
            memcpy(buffer + get_stream_info_offset(buffer_count, constants_size), stream_info.data(), stream_info_count * sizeof(VertexStreamInfo));
    }
};

} // namespace shader
