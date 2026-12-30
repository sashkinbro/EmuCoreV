// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later
//
// What the emulator knows about the files of the running game besides the open descriptors:
//  - the path redirections (sceFiosOverlayAdd). A game that keeps its data in an archive registers them once at start; without them a
//    restored game finds none of the files it streams later (Killzone Mercenary: weapon and level textures filled with other data);
//  - results of asynchronous operations the game has not collected yet;
//  - the priorities it set.
//
// IO section layout: [descriptor tables][this block][embedded files]. States saved before it lack the block:
//   u32 magic 'IOSS', u32 version (1, or 2 with the last field),
//   i32 next overlay id, u32 count, count x { i32 id, u32 type, u32 order, i32 process, str dst, str src },
//   u32 count, count x { i32 fd, u32 results, results x i64 },
//   i32 process default, i32 thread default, u32 count, count x { i32 fd, i32 priority },
//   version 2: str title whose save is mounted as savedata1:
#pragma once

#include <emucorev/savestate/state_io.h>

#include <io/state.h>

#include <algorithm>
#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace emucorev::savestate::io_session {

constexpr uint32_t kMagic = 0x53534F49; // "IOSS"
constexpr uint32_t kVersion = 1;
constexpr uint32_t kVersionWithMount = 2; // written only while a save is mounted, so that every other state opens in older versions too
constexpr uint32_t kMaxOverlays = 4096;
constexpr uint32_t kMaxPathBytes = 4096;
constexpr uint32_t kMaxDescriptors = 4096;

struct Session {
    bool present = false; // false: the state is older than this block
    SceUID next_overlay_id = 1;
    std::vector<FiosOverlay> overlays;
    async_io::AsyncOpTable::Results results;
    async_io::PriorityTable::Values priorities;
    std::string mounted_title; // its save is savedata1:, empty if none is mounted
};

inline void write(BufferWriter &buffer, IOState &io) {
    buffer.u32(kMagic);
    const std::string mounted = io.device_paths.savedata1.substr(io.device_paths.savedata1.rfind('/') + 1);
    buffer.u32(mounted.empty() ? kVersion : kVersionWithMount);
    {
        const std::lock_guard<std::mutex> lock(io.overlay_mutex);
        buffer.i32(io.next_overlay_id);
        buffer.u32(static_cast<uint32_t>(io.overlays.size()));
        for (const FiosOverlay &overlay : io.overlays) {
            buffer.i32(overlay.id);
            buffer.u32(overlay.type);
            buffer.u32(overlay.order);
            buffer.i32(overlay.process_id);
            buffer.str(overlay.dst);
            buffer.str(overlay.src);
        }
    }
    const auto results = io.async_ops.results();
    buffer.u32(static_cast<uint32_t>(results.size()));
    for (const auto &[fd, queue] : results) {
        buffer.i32(fd);
        buffer.u32(static_cast<uint32_t>(queue.size()));
        for (const int64_t result : queue)
            buffer.i64(result);
    }
    const auto priorities = io.priorities.values();
    buffer.i32(priorities.process_default);
    buffer.i32(priorities.thread_default);
    buffer.u32(static_cast<uint32_t>(priorities.by_fd.size()));
    for (const auto &[fd, priority] : priorities.by_fd) {
        buffer.i32(fd);
        buffer.i32(priority);
    }
    if (!mounted.empty())
        buffer.str(mounted);
}

// `reader` stands behind the descriptor tables. Leaves it behind the block, or untouched if there is none.
inline bool parse(BufferReader &reader, Session &session, std::string &error) {
    Session parsed;
    session = {};
    BufferReader ahead = reader;
    if (reader.remaining() < sizeof(uint32_t) || ahead.u32() != kMagic)
        return true;
    reader = ahead;
    const auto invalid = [&] { error = "invalid IO session table"; return false; };
    const auto text = [&](std::string &out) {
        const uint32_t length = reader.u32();
        if (!reader.ok() || length > kMaxPathBytes || length > reader.remaining())
            return false;
        out.resize(length);
        return (length == 0 || reader.bytes(out.data(), length)) && out.find('\0') == std::string::npos;
    };

    const uint32_t version = reader.u32();
    if (version != kVersion && version != kVersionWithMount)
        return invalid();
    parsed.present = true;
    parsed.next_overlay_id = reader.i32();
    const uint32_t overlay_count = reader.u32();
    if (!reader.ok() || parsed.next_overlay_id < 1 || overlay_count > kMaxOverlays)
        return invalid();
    for (uint32_t i = 0; i < overlay_count; i++) {
        FiosOverlay overlay;
        overlay.id = reader.i32();
        const uint32_t type = reader.u32(), order = reader.u32();
        overlay.process_id = reader.i32();
        if (!reader.ok() || overlay.id < 1 || overlay.id >= parsed.next_overlay_id || type > SCE_FIOS_OVERLAY_TYPE_WRITABLE || order > UINT8_MAX
            || std::any_of(parsed.overlays.begin(), parsed.overlays.end(), [&](const FiosOverlay &o) { return o.id == overlay.id; })
            || !text(overlay.dst) || !text(overlay.src))
            return invalid();
        overlay.type = static_cast<SceFiosOverlayType>(type);
        overlay.order = static_cast<uint8_t>(order);
        parsed.overlays.push_back(std::move(overlay));
    }

    const uint32_t result_count = reader.u32();
    if (!reader.ok() || result_count > kMaxDescriptors)
        return invalid();
    for (uint32_t i = 0; i < result_count; i++) {
        const int32_t fd = reader.i32();
        const uint32_t count = reader.u32();
        if (!reader.ok() || count == 0 || count > async_io::MAX_PENDING_PER_FD || count > reader.remaining() / sizeof(int64_t))
            return invalid();
        auto &queue = parsed.results[fd];
        if (!queue.empty())
            return invalid();
        for (uint32_t j = 0; j < count; j++)
            queue.push_back(reader.i64());
    }

    parsed.priorities.process_default = reader.i32();
    parsed.priorities.thread_default = reader.i32();
    const uint32_t priority_count = reader.u32();
    if (!reader.ok() || priority_count > kMaxDescriptors || priority_count > reader.remaining() / 8)
        return invalid();
    for (uint32_t i = 0; i < priority_count; i++) {
        const int32_t fd = reader.i32();
        parsed.priorities.by_fd[fd] = reader.i32();
    }
    if (version == kVersionWithMount
        && (!text(parsed.mounted_title) || parsed.mounted_title.empty() || !std::all_of(parsed.mounted_title.begin(), parsed.mounted_title.end(), [](const char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); })))
        return invalid();
    if (!reader.ok())
        return invalid();
    session = std::move(parsed);
    return true;
}

// A state without the block says nothing about the redirections: those of the running game stay.
inline void apply(IOState &io, Session session) {
    io.async_ops.assign(std::move(session.results));
    io.priorities.assign(std::move(session.priorities));
    if (!session.present)
        return;
    io.device_paths.savedata1 = session.mounted_title.empty() ? std::string{} : "user/" + io.user_id + "/savedata/" + session.mounted_title;
    const std::lock_guard<std::mutex> lock(io.overlay_mutex);
    io.overlays = std::move(session.overlays);
    io.next_overlay_id = session.next_overlay_id;
}

} // namespace emucorev::savestate::io_session
