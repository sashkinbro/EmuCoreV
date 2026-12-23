// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

// What the GPU has drawn lies in a mirror of the guest's memory. The guest sees it there only once it has been copied, and most of these
// pictures the CPU never looks at. So the guest's pages are closed instead, in small pieces, and only the piece that somebody touches is
// copied. A piece that is touched every time is copied right away, as closing it would only cost faults.

#include <mem/functions.h>
#include <mem/util.h>
#include <util/align.h>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace renderer::vulkan {

class GuestForward {
public:
    struct Rows {
        const uint8_t *source = nullptr;
        Address first = 0;
        uint32_t stride = 0;
        uint32_t row_bytes = 0;
        uint32_t count = 0;

        uint64_t end() const { return static_cast<uint64_t>(first) + static_cast<uint64_t>(count - 1) * stride + row_bytes; }
        bool operator==(const Rows &) const = default;
    };

    struct Host {
        uint32_t page_size = 4096;
        // closes the pages (at most piece_size) for reads and writes; the callback comes with the first of them, while they are still closed
        // for everybody
        std::function<void(Address begin, uint32_t size, ProtectCallback touched, std::weak_ptr<void> owner)> close;
        // tells those who keep something made of these bytes that they are different now
        std::function<void(Address begin, uint32_t size)> tell;
        // writes into pages, closed or not
        std::function<void(Address to, const uint8_t *from, uint32_t size)> write;
    };

    struct Counters {
        uint64_t pictures = 0;
        uint64_t touched = 0; // pieces
        uint64_t bytes_touched = 0, bytes_at_once = 0; // copied
        Address last_touch = 0;
    };

    void start(Host new_host) {
        const std::lock_guard<std::mutex> lock(shared->mutex);
        shared->host = std::move(new_host);
        shared->running = true;
    }

    bool started() const {
        const std::lock_guard<std::mutex> lock(shared->mutex);
        return shared->running;
    }

    // The GPU has finished these rows. Those who watch them are told once a read would already give the new picture.
    // False: the caller has to copy them now.
    bool defer(const Rows &rows) {
        if (rows.count == 0 || rows.row_bytes == 0 || rows.end() > UINT32_MAX - uint64_t{ piece_size })
            return false;
        std::vector<std::shared_ptr<Piece>> to_close;
        std::vector<std::pair<Address, Address>> to_copy;
        {
            const std::lock_guard<std::mutex> lock(shared->mutex);
            if (!shared->running)
                return false;
            shared->counters.pictures++;
            for_each_piece(rows, [&](const Address begin, const Address end) {
                const std::shared_ptr<Piece> piece = find_or_add(begin, end);
                if (piece && remember(*piece, rows)) {
                    if (!piece->closed) {
                        piece->closed = true;
                        to_close.push_back(piece);
                    }
                } else if (!to_copy.empty() && to_copy.back().second == begin) {
                    to_copy.back().second = end;
                } else {
                    to_copy.emplace_back(begin, end);
                }
            });
        }
        // Not under the lock: a fault holds the one of the memory when it comes here. Until the pages are closed the guest sees what was there
        // before, which is right, as it has not been told yet that the GPU is ready.
        for (const std::shared_ptr<Piece> &piece : to_close) {
            shared->host.close(piece->begin, piece->end - piece->begin,
                [state = std::weak_ptr<Shared>(shared), weak = std::weak_ptr<Piece>(piece)](const Address address, bool) {
                    const auto shared = state.lock();
                    const auto piece = weak.lock();
                    if (shared && piece) {
                        const std::lock_guard<std::mutex> lock(shared->mutex);
                        shared->open(*piece, address);
                    }
                    return true;
                },
                piece);
        }
        uint64_t copied = 0;
        for (const auto &[begin, end] : to_copy)
            copied += shared->copy(rows, begin, end);
        if (copied > 0) {
            const std::lock_guard<std::mutex> lock(shared->mutex);
            shared->counters.bytes_at_once += copied;
        }
        shared->host.tell(rows.first, static_cast<uint32_t>(rows.end() - rows.first));
        return true;
    }

    // The mirror of this part goes away: whatever waits is copied
    void finish(uint64_t begin, uint64_t end) {
        const std::lock_guard<std::mutex> lock(shared->mutex);
        std::erase_if(shared->pieces, [&](const auto &entry) {
            Piece &piece = *entry.second;
            if (piece.begin >= end || piece.end <= begin)
                return false;
            shared->copy_pending(piece);
            return true;
        });
    }

    // The end of the renderer: the mirrors are gone and nobody waits for a picture any more
    void forget() {
        const std::lock_guard<std::mutex> lock(shared->mutex);
        shared->pieces.clear();
    }

    Counters counters() const {
        const std::lock_guard<std::mutex> lock(shared->mutex);
        return shared->counters;
    }

    static constexpr uint32_t piece_size = max_closed_size;
    static constexpr size_t max_pieces = 4096;
    static constexpr size_t max_pending = 16;
    static constexpr uint32_t touches_to_give_up = 2;
    static constexpr uint32_t scenes_to_copy = 120;

private:
    struct Piece {
        Address begin = 0, end = 0;
        bool closed = false;
        std::vector<Rows> pending;
        uint32_t touched_in_a_row = 0;
        uint32_t copy_at_once = 0;
    };

    struct Shared {
        mutable std::mutex mutex;
        bool running = false;
        Host host;
        std::unordered_map<uint64_t, std::shared_ptr<Piece>> pieces; // by begin and end
        Counters counters;

        // the part of the rows that lies in [begin, end)
        uint64_t copy(const Rows &rows, const uint64_t begin, const uint64_t end) const {
            uint64_t copied = 0;
            const auto part = [&](const uint64_t first, const uint64_t last) {
                const uint64_t from = std::max(first, begin), to = std::min(last, end);
                if (from < to) {
                    host.write(static_cast<Address>(from), rows.source + (from - rows.first), static_cast<uint32_t>(to - from));
                    copied += to - from;
                }
            };
            if (rows.stride == rows.row_bytes || rows.count == 1) {
                part(rows.first, rows.end());
                return copied;
            }
            for (uint64_t row = begin > rows.first ? (begin - rows.first) / rows.stride : 0; row < rows.count; row++) {
                const uint64_t first = rows.first + row * rows.stride;
                if (first >= end)
                    break;
                part(first, first + rows.row_bytes);
            }
            return copied;
        }

        void copy_pending(Piece &piece) {
            for (const Rows &rows : piece.pending)
                counters.bytes_touched += copy(rows, piece.begin, piece.end);
            piece.pending.clear();
        }

        void open(Piece &piece, const Address address) {
            if (!piece.closed)
                return;
            copy_pending(piece);
            piece.closed = false;
            piece.touched_in_a_row++;
            counters.touched++;
            counters.last_touch = address;
        }
    };

    // A page that belongs to the picture only in part is a piece of its own: what lies beside the picture may be used all the time
    template <typename F>
    void for_each_piece(const Rows &rows, F &&f) const {
        const uint32_t page = shared->host.page_size;
        const uint64_t end = align_down(static_cast<uint32_t>(rows.end() + page - 1), page);
        const uint64_t whole_end = align_down(static_cast<uint32_t>(rows.end()), page);
        uint64_t at = align_down(rows.first, page);
        while (at < end) {
            uint64_t next = (at / piece_size + 1) * piece_size;
            if (at < rows.first)
                next = at + page;
            else if (at < whole_end)
                next = std::min(next, whole_end);
            next = std::min(next, end);
            f(static_cast<Address>(at), static_cast<Address>(next));
            at = next;
        }
    }

    // False: to be copied now
    bool remember(Piece &piece, const Rows &rows) {
        if (piece.closed) {
            // nobody has looked since the last time
            piece.touched_in_a_row = 0;
            if (std::find(piece.pending.begin(), piece.pending.end(), rows) == piece.pending.end()) {
                if (piece.pending.size() == max_pending)
                    shared->copy_pending(piece);
                piece.pending.push_back(rows);
            }
            return true;
        }
        if (piece.copy_at_once > 0) {
            piece.copy_at_once--;
            return false;
        }
        if (piece.touched_in_a_row >= touches_to_give_up) {
            // one try from time to time finds out when that has changed
            piece.touched_in_a_row = touches_to_give_up - 1;
            piece.copy_at_once = scenes_to_copy;
            return false;
        }
        piece.pending.assign(1, rows);
        return true;
    }

    std::shared_ptr<Piece> find_or_add(const Address begin, const Address end) {
        auto &pieces = shared->pieces;
        const uint64_t key = static_cast<uint64_t>(begin) << 32 | end;
        if (const auto found = pieces.find(key); found != pieces.end())
            return found->second;
        if (pieces.size() == max_pieces) {
            // an open one has nothing to copy
            std::erase_if(pieces, [](const auto &entry) { return !entry.second->closed; });
            if (pieces.size() == max_pieces)
                return nullptr;
        }
        return pieces.emplace(key, std::make_shared<Piece>(Piece{ begin, end })).first->second;
    }

    std::shared_ptr<Shared> shared = std::make_shared<Shared>();
};

} // namespace renderer::vulkan
