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

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>

// Work a restored session still has to prepare before its first frames can run at full speed: shaders and pipelines to compile,
// textures and surfaces to create and upload, guest code to translate. Every such site calls note() (or holds a Scope while it blocks);
// the load gate (renderer/first_frame_settle.h) watches the counters and releases the game when a whole frame found nothing new.
namespace prepared_work {

enum class Kind : uint32_t { Pipeline, Texture, Image, GuestCode, Count };

inline std::atomic<uint64_t> by_kind[static_cast<size_t>(Kind::Count)] = {};
inline std::atomic<uint64_t> events{ 0 };       // finished or started preparation steps, ever
inline std::atomic<uint32_t> busy{ 0 };         // preparation steps in progress right now
inline std::atomic<int64_t> last_end_ns{ 0 };   // steady clock, end of the latest step

inline int64_t steady_ns() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

inline void note(Kind kind) {
    by_kind[static_cast<size_t>(kind)].fetch_add(1, std::memory_order_relaxed);
    events.fetch_add(1, std::memory_order_relaxed);
    last_end_ns.store(steady_ns(), std::memory_order_relaxed);
}

// A step that finishes later on another thread (an async pipeline compile): begin() when it is queued, end() when it is done.
inline void begin() { busy.fetch_add(1, std::memory_order_relaxed); }
inline void end(Kind kind) {
    busy.fetch_sub(1, std::memory_order_relaxed);
    note(kind);
}

struct Scope {
    explicit Scope(Kind kind) : kind_(kind) { busy.fetch_add(1, std::memory_order_relaxed); }
    ~Scope() {
        busy.fetch_sub(1, std::memory_order_relaxed);
        note(kind_);
    }
    Scope(const Scope &) = delete;
    Scope &operator=(const Scope &) = delete;

private:
    Kind kind_;
};

} // namespace prepared_work
