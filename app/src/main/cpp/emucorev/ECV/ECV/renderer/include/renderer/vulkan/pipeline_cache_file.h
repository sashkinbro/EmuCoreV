// Identity + validation of the on-disk Vulkan pipeline cache (docs/bugs/B148-stale-pipeline-cache-crash.md).
// A blob is handed to vkCreatePipelineCache ONLY if the driver fields below match the running driver and the payload hash
// verifies. The driver finds its entries by the pipeline's contents, so a blob of another app build is as good; the first run
// with one is watched all the same (foreign_blob_marker_name). Pure logic, host-tested (app/src/test/core-host/pipeline_cache_file_tests.cpp).
#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

namespace renderer::vulkan {

inline constexpr uint32_t pipeline_cache_file_magic = 0xBEEF4324; // 4324: outlives an app update

// Bump when descriptor set layouts, push constants or render passes change in a way a driver may leave out of the key of its
// cache entries: every blob is then discarded once.
inline constexpr uint32_t pipeline_abi_version = 1;

// Lives next to the blob while the first pipelines are made with a blob another build wrote. Still there at the next start: that
// run died, and the blob is not used again (B148: such a run crashed in vkCreateGraphicsPipelines on Adreno).
inline constexpr const char *foreign_blob_marker_name = "pipeline-cache.marker";
inline constexpr uint64_t foreign_blob_trusted_pipelines = 32;
inline constexpr uint64_t foreign_blob_trusted_seconds = 10;
// A blob of another translator keeps entries for SPIR-V that no longer exists; past this size it is not worth carrying on.
inline constexpr uint64_t stale_blob_max_bytes = 32ull << 20;

struct PipelineCacheIdentity {
    uint64_t binary_id = 0; // who wrote it (ELF build id / file stamp); not a reason to reject
    uint64_t translator_hash = 0; // shader_cache_key(): the pipeline keys are only trusted when this matches
    uint32_t abi_version = pipeline_abi_version;
    uint32_t translator_version = 0; // shader::CURRENT_VERSION: SPIR-V generator / translator revision
    uint32_t driver_version = 0;
    uint32_t api_version = 0;
    uint32_t vendor_id = 0;
    uint32_t device_id = 0;
    std::array<uint8_t, 16> uuid{}; // VkPhysicalDeviceProperties::pipelineCacheUUID

    bool operator==(const PipelineCacheIdentity &) const = default;
};

struct PipelineCacheFileHeader {
    uint32_t magic = pipeline_cache_file_magic;
    uint32_t header_size = 0; // set by make_header()
    PipelineCacheIdentity identity;
    uint64_t blob_size = 0;
    uint64_t blob_hash = 0; // XXH3_64 of the blob
    uint64_t pipeline_count = 0; // number of 64-bit pipeline keys that follow the header
};

inline PipelineCacheFileHeader make_header(const PipelineCacheIdentity &id, uint64_t blob_size, uint64_t blob_hash, uint64_t pipeline_count) {
    PipelineCacheFileHeader h;
    h.header_size = sizeof(PipelineCacheFileHeader);
    h.identity = id;
    h.blob_size = blob_size;
    h.blob_hash = blob_hash;
    h.pipeline_count = pipeline_count;
    return h;
}

// File layout: header, pipeline keys, blob. A writer sizes the file for its keys, lets the driver put the blob at this offset and
// then fills in the part before it, so the blob (tens of MB) is never copied.
inline size_t pipeline_cache_blob_offset(size_t key_count) {
    return sizeof(PipelineCacheFileHeader) + key_count * sizeof(uint64_t);
}

inline void seal_pipeline_cache_file(std::vector<uint8_t> &file, const PipelineCacheIdentity &id, const std::vector<uint64_t> &keys, uint64_t blob_hash) {
    const size_t offset = pipeline_cache_blob_offset(keys.size());
    const PipelineCacheFileHeader header = make_header(id, file.size() - offset, blob_hash, keys.size());
    std::memcpy(file.data(), &header, sizeof(header));
    if (!keys.empty())
        std::memcpy(file.data() + sizeof(header), keys.data(), keys.size() * sizeof(uint64_t));
}

enum class CacheReject : uint8_t {
    None,
    TooSmall,
    Format, // other magic / header size (older build wrote it)
    Abi, // pipelines are laid out differently
    Unsafe, // the last run died with this blob of another build
    Translator,
    Driver, // driver / api version
    Device, // vendor / device / pipelineCacheUUID
    Truncated, // the file is shorter than the header says
    Corrupt, // payload hash mismatch
};

inline const char *to_string(CacheReject r) {
    switch (r) {
    case CacheReject::None: return "accepted";
    case CacheReject::TooSmall: return "file too small";
    case CacheReject::Format: return "other file format";
    case CacheReject::Abi: return "pipeline layout changed";
    case CacheReject::Unsafe: return "the last run with this blob of another build died";
    case CacheReject::Translator: return "shader translator changed";
    case CacheReject::Driver: return "driver version changed";
    case CacheReject::Device: return "other GPU or pipeline cache uuid";
    case CacheReject::Truncated: return "file truncated";
    case CacheReject::Corrupt: return "payload hash mismatch";
    }
    return "?";
}

// structural + identity checks; the payload hash is verified by the caller once the bytes are read (CacheReject::Corrupt)
inline CacheReject validate_header(const PipelineCacheFileHeader &h, const PipelineCacheIdentity &expected, uint64_t file_size) {
    if (file_size < sizeof(PipelineCacheFileHeader))
        return CacheReject::TooSmall;
    if (h.magic != pipeline_cache_file_magic || h.header_size != sizeof(PipelineCacheFileHeader))
        return CacheReject::Format;
    // order = what a developer wants to read first in the log
    if (h.identity.abi_version != expected.abi_version)
        return CacheReject::Abi;
    if (h.identity.translator_version != expected.translator_version)
        return CacheReject::Translator;
    if (h.identity.translator_hash != expected.translator_hash && h.blob_size > stale_blob_max_bytes)
        return CacheReject::Translator;
    if (h.identity.driver_version != expected.driver_version || h.identity.api_version != expected.api_version)
        return CacheReject::Driver;
    if (h.identity.vendor_id != expected.vendor_id || h.identity.device_id != expected.device_id || h.identity.uuid != expected.uuid)
        return CacheReject::Device;
    // overflow-safe: both counts come from the file
    const uint64_t room = file_size - sizeof(PipelineCacheFileHeader);
    if (h.pipeline_count > room / sizeof(uint64_t) || h.blob_size > room || h.pipeline_count * sizeof(uint64_t) > room - h.blob_size)
        return CacheReject::Truncated;
    return CacheReject::None;
}

} // namespace renderer::vulkan
