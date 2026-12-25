#pragma once

#include <emucorev/savestate/gpu_buffer_stream.h>
#include <renderer/vulkan/surface_cache_snapshot.h>
#include <renderer/vulkan/context_snapshot.h>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct EmuEnvState;

namespace emucorev::savestate {
class MemoryImage;
struct GxmSnapshot;

using GpuBufferPage = GpuSnapshotPage;
using GpuBufferSnapshot = GpuSnapshotBuffer;
struct GpuTargetSnapshot {
    Address address = 0;
    vkutil::ImageSnapshot color;
    vkutil::ImageSnapshot depth_stencil;
};
struct GpuContextClock {
    Address address = 0;
    uint64_t frame = 0;
    uint64_t scene = 0;
};
struct GpuSnapshot {
    uint32_t schema_version = 2;
    uint32_t mapping_method = 0;
    float resolution = 1;
    int32_t last_scene = 0;
    int32_t current_frame = 0;
    renderer::vulkan::SurfaceCacheSnapshot surfaces;
    std::vector<GpuBufferSnapshot> buffers;
    std::shared_ptr<GpuPageStore> page_store;
    std::vector<GpuTargetSnapshot> targets;
    std::vector<GpuContextClock> clocks;
    std::vector<renderer::vulkan::VKContextSnapshot> contexts;
};

// Rendering must be frozen between command batches, with GPU waits drained.
bool capture_gpu_state(EmuEnvState &, GpuSnapshot &, std::string &error);
bool encode_gpu_state(const GpuSnapshot &, std::vector<uint8_t> &, std::string &error);
bool encode_gpu_state_metadata(const GpuSnapshot &, std::vector<uint8_t> &, std::string &error);
bool parse_gpu_state(const std::vector<uint8_t> &, GpuSnapshot &, std::string &error);
bool write_gpu_buffer_pages(Writer &, const GpuSnapshot &, std::string &error);
bool parse_gpu_buffer_pages(SectionReader &, GpuSnapshot &, const fs::path &staging_directory, std::string &error);
// Buffers mapped over memory the game has freed since (without sceGxmUnmapMemory), and a visibility buffer that is gone. The same
// rule takes the same regions out of the GXM state (drop_dead_gxm_references). Always true.
bool drop_dead_gpu_memory(GpuSnapshot &, const MemoryImage &);
uint64_t gpu_buffer_page_payload_bound(const GpuSnapshot &);
// A surface-cache entry keeps describing its guest range after the game frees that memory
// (the entry just sits in the LRU queue until the slot is reused), so a live cache can hold
// entries whose range is no longer mapped. They cannot be read back, written back or
// trapped, and the next lookup would invalidate them anyway. Turn each such active slot
// into an inactive one instead of keeping a dangling reference. `mapped(address, size)` tells
// whether a guest range is fully allocated. Returns the number of dropped entries.
// Applied when a state is captured and, for states saved before that, when one is loaded.
size_t drop_unmapped_surface_cache_entries(renderer::vulkan::SurfaceCacheSnapshot &,
    const std::function<bool(uint64_t address, uint64_t size)> &mapped);
bool validate_gpu_state(const GpuSnapshot &, const MemoryImage &, std::string &error);
bool validate_gpu_gxm_references(const GpuSnapshot &, const GxmSnapshot &, std::string &error);
bool capture_gpu_buffer_pages(const uint8_t *cpu, const uint8_t *gpu, uint32_t mapping_size,
    uint64_t allocation_size, uint64_t byte_budget, std::vector<GpuBufferPage> &, std::string &error,
    uint64_t *required_payload_bytes = nullptr);
// Wait for device work and every live Vulkan request-reader CPU handler before capture.
bool wait_gpu_snapshot_idle(EmuEnvState &, std::string &error);
// Drain and stop old GPU request readers before destroying GXM contexts.
bool prepare_gpu_teardown(EmuEnvState &, std::string &error);
// Old contexts/workers must be joined and caches reset before reconstruction.
bool prepare_gpu_state_restore(EmuEnvState &, std::string &error);
// GXM mappings, targets and logical contexts must already have been recreated.
bool restore_gpu_state(EmuEnvState &, const GpuSnapshot &, std::string &error);
}
