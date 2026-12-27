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

#include <gxm/program_sources.h>
#include <gxm/ring_reuse.h>
#include <gxm/types.h>
#include <mem/ptr.h>
#include <renderer/gxm_types.h>
#include <renderer/snapshot_gate.h>
#include <threads/queue.h>

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct EmuEnvState;
struct SceGxmContext;
struct SceGxmRenderTarget;
struct PendingDisplaySubmission;

enum class DisplayWorkerPhase : uint32_t {
    Idle,
    WaitOldSync,
    WaitNewSync,
    StartCallback,
    WaitCallback,
    Complete
};

struct SceGxmInitializeParams {
    uint32_t flags = 0;
    uint32_t displayQueueMaxPendingCount = 0;
    Ptr<void> displayQueueCallback;
    uint32_t displayQueueCallbackDataSize = 0;
    uint32_t parameterBufferSize = 0;
};

struct DisplayCallback {
    Address data;
    Ptr<SceGxmSyncObject> old_sync;
    Ptr<SceGxmSyncObject> new_sync;
    uint32_t old_sync_timestamp;
    uint32_t new_sync_timestamp;
    bool frame_predicted;
};

struct MemoryMapInfo {
    Address offset;
    std::uint32_t size;
    std::uint32_t perm;
};

// Host-side creation parameters for objects whose host data cannot survive a
// process restart. The save-state engine rebuilds renderer objects from these.
struct FragmentProgramInfo {
    Ptr<const SceGxmProgram> program;
    // A fragment program can outlive the caller's GXP allocation. Keep the
    // original bytes so renderer state can be rebuilt after a save/load.
    std::shared_ptr<const std::vector<uint8_t>> program_source;
    bool has_blend = false;
    SceGxmBlendInfo blend{};
    bool is_mask_update = false;
    // guest address of the shader patcher whose cache holds this program (0: not cached, or an older save)
    Address patcher = 0;
    // creation arguments that only help the renderer prepare its shaders (0: not given, or an older save)
    SceGxmOutputRegisterFormat output_format = SCE_GXM_OUTPUT_REGISTER_FORMAT_DECLARED;
    uint64_t vertex_gxp_hash = 0;
};

struct VertexProgramInfo {
    Ptr<const SceGxmProgram> program;
    std::shared_ptr<const std::vector<uint8_t>> program_source;
    std::vector<SceGxmVertexAttribute> attributes;
    std::vector<SceGxmVertexStream> streams;
    uint64_t key_hash = 0;
    // guest address of the shader patcher whose cache holds this program (0: an older save)
    Address patcher = 0;
};

// Per-context rasteriser state the firmware keeps in its context words but no renderer path consumes yet (W buffer, W clamp,
// line last pixel). Host only: not part of the save-state layout of GxmContextState.
// libgxm 3.74 context initialisation (0x8100ecf4): W clamp enabled (control word 0x8000), W clamp value 0x3727C5AC (1e-5)
struct GxmContextHwState {
    uint32_t w_buffer_mode = 0;
    uint32_t w_clamp_mode = 0x8000u;
    float w_clamp_value = 1e-5f;
    uint32_t front_line_fill_last_pixel = 0;
    uint32_t back_line_fill_last_pixel = 0;
};

// Frames given to the renderer whose commands it has not gone through yet, i.e. whose vertices, indices and uniforms it may still
// read from guest memory. The GPU of the console processes the vertices of a scene while it still shades the scene before, so a
// game that waited for frame N - 2 to be shown writes over the vertices of frame N - 1; the renderer has to be past them by then.
class UnreadFrames {
    std::atomic<uint32_t> sent{ 0 };
    std::atomic<uint32_t> read{ 0 };

public:
    void add() { sent.fetch_add(1, std::memory_order_acq_rel); }
    // render thread; a frame of before the last clear is not counted
    void done() {
        if (read.load(std::memory_order_relaxed) != sent.load(std::memory_order_acquire))
            read.fetch_add(1, std::memory_order_release);
    }
    // the render thread's commands were dropped or belong to an earlier session
    void clear() { read.store(sent.load(std::memory_order_acquire), std::memory_order_release); }
    bool none() const { return read.load(std::memory_order_acquire) == sent.load(std::memory_order_relaxed); }
};

struct GxmState {
    SceGxmInitializeParams params;
    UnreadFrames unread_frames;
    std::unordered_map<Address, GxmContextHwState> context_hw_state;
    std::mutex context_hw_state_mutex;

    renderer::SnapshotGate display_snapshot_gate;
    Queue<DisplayCallback> display_queue;
    SceUID display_queue_thread;
    std::thread display_host_thread;
    DisplayWorkerPhase display_phase = DisplayWorkerPhase::Idle;
    Address display_previous_entry_point = 0;
    uint32_t display_sync_wait_ticks = 0;
    std::mutex display_submissions_mutex;
    std::map<SceUID, std::shared_ptr<PendingDisplaySubmission>> pending_display_submissions;

    // global timestamp used by sync objects
    std::atomic<uint32_t> global_timestamp{ 1 };
    // last display operation, as given by the global timestamp
    uint32_t last_display_global = 0;

    Ptr<uint32_t> notification_region;

    std::mutex sync_objects_mutex;
    std::unordered_set<SceGxmSyncObject *> sync_objects;

    std::map<Address, MemoryMapInfo> memory_mapped_regions;
    // sceGxmMapMemory / UnmapMemory (any guest thread) against the readers on the drawing threads
    mutable std::shared_mutex memory_mapped_regions_mutex;
    std::shared_mutex callback_lock; // held shared while a memory callback of the game runs
    // Guards the deferred contexts map and every deferred context's command-list ranges: deferred
    // contexts record (and recycle) command lists on game worker threads while another thread runs
    // sceGxmExecuteCommandList, which looks lists up across all deferred contexts and copies them.
    std::recursive_mutex command_lists_mutex;
    std::unordered_map<SceGxmContext *, Address> immediate_contexts;
    // per immediate context (guest address): which scene each part of its default uniform rings was given to (gxm/ring_reuse.h)
    std::unordered_map<Address, gxm::ContextRingReuse> ring_reuse;
    Address last_immediate_context = 0;
    std::unordered_map<SceGxmContext *, Address> deferred_contexts;
    std::unordered_map<SceGxmRenderTarget *, Address> render_targets;

    gxm::ProgramSources program_sources{ 32ull * 1024 * 1024 };
    // a loading thread makes programs while another one draws; saving and loading a state happens with both at rest
    mutable std::shared_mutex programs_mutex;
    std::unordered_map<Address, FragmentProgramInfo> fragment_programs;
    std::unordered_map<Address, VertexProgramInfo> vertex_programs;
    std::unordered_map<Address, SceGxmShaderPatcherParams> shader_patchers;

    // Pending display queue entries restored by a save-state load.
    std::vector<DisplayCallback> restored_display_queue;

    void stop_display_host() {
        display_snapshot_gate.stop();
        display_queue.abort();
        if (display_host_thread.joinable())
            display_host_thread.join();
    }

    void deinit() {
        stop_display_host();

        {
            const std::lock_guard<std::mutex> lock(sync_objects_mutex);
            sync_objects.clear();
        }

        {
            const std::unique_lock lock(memory_mapped_regions_mutex);
            memory_mapped_regions.clear();
        }
        display_queue.reset();
        // A restore that never restarted the queue must not replay into the next process (B151).
        restored_display_queue.clear();
        pending_display_submissions.clear();
        display_snapshot_gate.reset();
        params = {};
        display_queue_thread = 0;
        display_phase = DisplayWorkerPhase::Idle;
        display_previous_entry_point = 0;
        display_sync_wait_ticks = 0;
        global_timestamp = 1;
        last_display_global = 0;
        notification_region = Ptr<uint32_t>(0);
        immediate_contexts.clear();
        last_immediate_context = 0;
        deferred_contexts.clear();
        render_targets.clear();
        fragment_programs.clear();
        vertex_programs.clear();
        shader_patchers.clear();
    }
};
