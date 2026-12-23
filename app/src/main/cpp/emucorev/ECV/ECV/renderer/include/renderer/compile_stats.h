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

// Where the time of shader and pipeline work goes: one counter triple per kind of work and, when a system trace is being
// recorded, an ATrace section of the same name (Perfetto shows them on the thread that did the work or waited). The events
// are rare (first uses, saves), so the timers are always on; without a trace they cost two clock reads.
// Debug builds only, like the lab recorder (ECV_LAB_PROF, cmake/AttachToECV.cmake): in release the macros at the end expand to
// nothing and nothing else here exists. Use the macros, never the classes, outside an #if ECV_LAB_PROF block.
// No emulator dependencies, unit tested on the host (app/src/test/core-host/compile_stats_tests.cpp).

#if ECV_LAB_PROF

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>

#if defined(__ANDROID__)
#include <android/trace.h>
#endif

namespace renderer {

enum class CompileEvent : uint8_t {
    // the render thread is blocked
    SyncCompile, // a pipeline built in place by the draw that needs it
    CacheProbe, // "already in the driver cache?" probe of a pipeline that is then compiled asynchronously
    ScenePrecompile, // the pipelines of one scene built in parallel, the render thread takes part and waits
    PrewarmWait, // a draw waits for the background job that builds its pipeline
    CacheSave, // render thread part of a cache save
    CacheMerge, // the scene workers' driver caches merged into the main one, its lock included
    // everything else: parts of the above, or work of other threads
    RenderGateWait, // the render thread waits for a shader or a pipeline library another thread builds
    WorkerGateWait, // the same wait on a worker thread
    SceneCompile, // one pipeline of a ScenePrecompile
    AsyncCompile, // one pipeline of the asynchronous compile threads
    PrewarmCompile, // one pipeline of the background prewarm
    ShaderTranslate, // GXP to SPIR-V and the shader module
    LibraryBuild, // one graphics pipeline library
    LtoLink, // link-time optimised relink of a fast-linked pipeline
    CacheSerialize, // vkGetPipelineCacheData
    CacheWrite, // pipeline cache file written
    MergeDeferred, // the scene workers' caches could not be merged now (count only)
    Count
};

inline constexpr size_t compile_event_count = static_cast<size_t>(CompileEvent::Count);

constexpr bool compile_event_blocks_render(CompileEvent event) {
    return event <= CompileEvent::CacheMerge;
}

constexpr const char *compile_event_name(CompileEvent event) {
    switch (event) {
    case CompileEvent::SyncCompile: return "ECV sync compile";
    case CompileEvent::CacheProbe: return "ECV cache probe";
    case CompileEvent::ScenePrecompile: return "ECV scene precompile";
    case CompileEvent::PrewarmWait: return "ECV prewarm wait";
    case CompileEvent::CacheSave: return "ECV cache save";
    case CompileEvent::CacheMerge: return "ECV cache merge";
    case CompileEvent::RenderGateWait: return "ECV render gate wait";
    case CompileEvent::WorkerGateWait: return "ECV worker gate wait";
    case CompileEvent::SceneCompile: return "ECV scene compile";
    case CompileEvent::AsyncCompile: return "ECV async compile";
    case CompileEvent::PrewarmCompile: return "ECV prewarm compile";
    case CompileEvent::ShaderTranslate: return "ECV shader translate";
    case CompileEvent::LibraryBuild: return "ECV library build";
    case CompileEvent::LtoLink: return "ECV LTO link";
    case CompileEvent::CacheSerialize: return "ECV cache serialize";
    case CompileEvent::CacheWrite: return "ECV cache write";
    case CompileEvent::MergeDeferred: return "ECV merge deferred";
    case CompileEvent::Count: break;
    }
    return "ECV ?";
}

struct CompileStats;
// one line for a frame that waited long for the work above: what it waited for (pipeline_cache.cpp)
void log_compile_frame(const CompileStats &stats, uint64_t blocked_ns);

struct CompileStats {
    struct Counter {
        std::atomic<uint32_t> count{ 0 };
        std::atomic<uint64_t> total_ns{ 0 };
        std::atomic<uint64_t> max_ns{ 0 };

        void add(uint64_t ns) {
            count.fetch_add(1, std::memory_order_relaxed);
            total_ns.fetch_add(ns, std::memory_order_relaxed);
            raise(max_ns, ns);
        }
    };
    // frames the render thread spent at least this long blocked on the work above
    static constexpr std::array<uint64_t, 3> frame_limits_ns{ 8'000'000, 33'000'000, 100'000'000 };

    std::array<Counter, compile_event_count> events;
    std::atomic<uint32_t> frames{ 0 };
    std::array<std::atomic<uint32_t>, frame_limits_ns.size()> frames_over{};
    std::atomic<uint64_t> worst_frame_ns{ 0 };
    std::atomic<uint64_t> frame_blocked_ns{ 0 }; // the frame being drawn
    // render thread: the totals at the end of the last frame that was blocked at all
    static constexpr uint64_t report_frame_ns = 20'000'000;
    std::array<uint32_t, compile_event_count> seen_count{};
    std::array<uint64_t, compile_event_count> seen_ns{};

    Counter &operator[](CompileEvent event) { return events[static_cast<size_t>(event)]; }

    // render thread, once per presented frame
    void end_frame() {
        frames.fetch_add(1, std::memory_order_relaxed);
        const uint64_t blocked = frame_blocked_ns.exchange(0, std::memory_order_relaxed);
        if (blocked == 0)
            return;
        for (size_t i = 0; i < frame_limits_ns.size(); i++)
            if (blocked >= frame_limits_ns[i])
                frames_over[i].fetch_add(1, std::memory_order_relaxed);
        raise(worst_frame_ns, blocked);
        if (blocked >= report_frame_ns)
            log_compile_frame(*this, blocked);
        for (size_t i = 0; i < compile_event_count; i++) {
            seen_count[i] = events[i].count.load(std::memory_order_relaxed);
            seen_ns[i] = events[i].total_ns.load(std::memory_order_relaxed);
        }
    }

    void reset() {
        for (Counter &c : events) {
            c.count = 0;
            c.total_ns = 0;
            c.max_ns = 0;
        }
        frames = 0;
        for (auto &n : frames_over)
            n = 0;
        worst_frame_ns = 0;
        frame_blocked_ns = 0;
        seen_count = {};
        seen_ns = {};
    }

    static void raise(std::atomic<uint64_t> &max, uint64_t value) {
        uint64_t seen = max.load(std::memory_order_relaxed);
        while (value > seen && !max.compare_exchange_weak(seen, value, std::memory_order_relaxed)) {
        }
    }
};

inline CompileStats &compile_stats() {
    static CompileStats stats;
    return stats;
}

// Times its scope. Blocking events nest (a merge inside a scene precompile): only the outermost counts towards the frame.
class CompileTimer {
public:
    explicit CompileTimer(CompileEvent event)
        : event(event) {
        if (compile_event_blocks_render(event))
            depth()++;
#if defined(__ANDROID__)
        traced = ATrace_isEnabled();
        if (traced)
            ATrace_beginSection(compile_event_name(event));
#endif
        start = std::chrono::steady_clock::now();
    }
    ~CompileTimer() {
        const uint64_t ns = elapsed_ns();
#if defined(__ANDROID__)
        if (traced)
            ATrace_endSection();
#endif
        CompileStats &stats = compile_stats();
        stats[event].add(ns);
        if (compile_event_blocks_render(event) && --depth() == 0)
            stats.frame_blocked_ns.fetch_add(ns, std::memory_order_relaxed);
    }
    CompileTimer(const CompileTimer &) = delete;
    CompileTimer &operator=(const CompileTimer &) = delete;

    uint64_t elapsed_ns() const {
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
    }

    // the calling thread is inside a blocking event
    static bool blocking_render() { return depth() > 0; }

private:
    static int &depth() {
        thread_local int value = 0;
        return value;
    }

    const CompileEvent event;
    [[maybe_unused]] bool traced = false;
    std::chrono::steady_clock::time_point start;
};

// one line with the events that happened, only when it changed since the last call (pipeline_cache.cpp)
void log_compile_stats(const char *phase);

inline CompileEvent gate_wait_event() {
    return CompileTimer::blocking_render() ? CompileEvent::RenderGateWait : CompileEvent::WorkerGateWait;
}

} // namespace renderer

// times the rest of the enclosing scope
#define COMPILE_SCOPE(event) const ::renderer::CompileTimer compile_scope_##event(::renderer::CompileEvent::event)
// a timer that starts later, and maybe never: declare, begin (again: no effect), end
#define COMPILE_TIMER(name) std::optional<::renderer::CompileTimer> name
#define COMPILE_TIMER_BEGIN(name, event) \
    do { \
        if (!name) \
            name.emplace(event); \
    } while (0)
#define COMPILE_TIMER_END(name) name.reset()
#define COMPILE_FRAME_END() ::renderer::compile_stats().end_frame()
#define COMPILE_STATS_RESET() ::renderer::compile_stats().reset()
#define COMPILE_STATS_LOG(phase) ::renderer::log_compile_stats(phase)

#else

#define COMPILE_SCOPE(event) static_assert(true)
#define COMPILE_TIMER(name) static_assert(true)
#define COMPILE_TIMER_BEGIN(name, event) static_cast<void>(0)
#define COMPILE_TIMER_END(name) static_cast<void>(0)
#define COMPILE_FRAME_END() static_cast<void>(0)
#define COMPILE_STATS_RESET() static_cast<void>(0)
#define COMPILE_STATS_LOG(phase) static_cast<void>(0)

#endif
