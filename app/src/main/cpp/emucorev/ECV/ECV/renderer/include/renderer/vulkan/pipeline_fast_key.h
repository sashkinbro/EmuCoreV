// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// The last pipeline a draw resolved: a draw whose inputs are byte-identical to the previous resolved one returns the same pipeline
// without hashing the state or touching the pipeline maps. Header-only and free of Vulkan types so a host test covers it.
#pragma once

#include <gxm/types.h>

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace renderer::vulkan {

// `Handle` is the pipeline handle type (only copied and compared with null)
template <typename Handle>
struct PipelineFastKey {
    static constexpr size_t max_prefix = 512;

    // the pipeline identity inputs besides the record prefix
    struct Extra {
        uint64_t fragment_program = 0; // guest address of the fragment program object
        uint64_t vertex_program = 0;
        uint64_t blending_hash = 0; // read from the program objects: an object recreated at the same address must not match
        uint64_t key_hash = 0;
        uint64_t type = 0;
        uint64_t variant = 0;
        uint64_t color_format = 0;
        uint64_t ds_format = 0;
        uint64_t ds_tests = 0; // depth test, stencil test and dropped raw copy bits
        uint64_t samples = 0;
        uint64_t texture_formats = 0; // formats the fragment shader depends on (fragment_format_key)
        bool operator==(const Extra &) const = default;
    };

    // true when the inputs equal the ones of the stored pipeline. `skip_offset`/`skip_size` is a byte range of the prefix that is
    // not part of the identity (the cull mode with extended dynamic state), skip_size 0 for none.
    bool matches(const void *prefix, size_t len, size_t skip_offset, size_t skip_size, const Extra &extra) const {
        if (!valid_ || len != len_ || skip_offset != skip_offset_ || skip_size != skip_size_ || !(extra == extra_))
            return false;
        const auto *a = static_cast<const uint8_t *>(prefix);
        if (skip_size == 0)
            return std::memcmp(a, bytes_, len) == 0;
        return std::memcmp(a, bytes_, skip_offset) == 0
            && std::memcmp(a + skip_offset + skip_size, bytes_ + skip_offset + skip_size, len - skip_offset - skip_size) == 0;
    }

    // remember a ready pipeline (never a null / compiling / failed one: those must be looked up again)
    void store(const void *prefix, size_t len, size_t skip_offset, size_t skip_size, const Extra &extra, Handle pipeline) {
        if (len > max_prefix || skip_offset + skip_size > len) {
            valid_ = false;
            return;
        }
        std::memcpy(bytes_, prefix, len);
        len_ = len;
        skip_offset_ = skip_offset;
        skip_size_ = skip_size;
        extra_ = extra;
        pipeline_ = pipeline;
        valid_ = true;
    }

    // the pipelines it may hold are going away
    void invalidate() { valid_ = false; }
    bool valid() const { return valid_; }
    Handle pipeline() const { return pipeline_; }

private:
    bool valid_ = false;
    size_t len_ = 0;
    size_t skip_offset_ = 0;
    size_t skip_size_ = 0;
    Extra extra_{};
    Handle pipeline_{};
    alignas(8) uint8_t bytes_[max_prefix];
};

// Assigns `value` and tells whether it differed: the state setters flag a pipeline refresh only for an actual change.
template <typename T>
inline bool assign_changed(T &dst, const T &value) {
    if (dst == value)
        return false;
    dst = value;
    return true;
}

// Fine-grained extended dynamic state (EDS1) capabilities enabled on the active device.
enum EdsDynamicBits : uint32_t {
    EDS_NONE = 0,
    EDS_CULL_MODE = 1u << 0,
    EDS_PRIMITIVE_TOPO = 1u << 1,
    EDS_DEPTH_STATE = 1u << 2,
    EDS_STENCIL_STATE = 1u << 3,
    EDS_ALL_FULL = EDS_CULL_MODE | EDS_PRIMITIVE_TOPO | EDS_DEPTH_STATE | EDS_STENCIL_STATE,
};

// Canonical primitive type for pipeline keys when VK_EXT_extended_dynamic_state makes topology dynamic within a topology class.
constexpr SceGxmPrimitiveType eds_pipeline_primitive_type(SceGxmPrimitiveType type) {
    switch (type) {
    case SCE_GXM_PRIMITIVE_TRIANGLES:
    case SCE_GXM_PRIMITIVE_TRIANGLE_STRIP:
    case SCE_GXM_PRIMITIVE_TRIANGLE_FAN:
        return SCE_GXM_PRIMITIVE_TRIANGLES;
    default:
        return type;
    }
}

} // namespace renderer::vulkan
