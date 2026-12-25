// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

// What the GPU has drawn lies in a mirror of the guest's memory. The guest sees it there only once it has been copied, and most of these
// pictures the CPU never looks at. So the guest's pages are closed instead, in small pieces, and only the piece that somebody touches is
// copied. A piece that is touched every time is copied right away, as closing it would only cost faults.
//
// A picture nobody has looked at for some time does not even get into the mirror (leave): it stays in its image on the GPU. Whoever touches
// it has to ask the renderer for it and wait (missing_at, fetch) until it has arrived.

#include <mem/functions.h>
#include <mem/util.h>
#include <renderer/shared_memory_read.h>
#include <util/align.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace renderer::vulkan {

class GuestForward {
public:
    // Makes the guest's bytes of some rows out of the source, `stride` bytes for each
    using Make = std::function<void(uint8_t *to, uint32_t first_row, uint32_t row_count)>;

    struct Rows {
        // the guest's bytes, or with `make` what they are made of (which `make` keeps alive)
        const uint8_t *source = nullptr;
        Address first = 0;
        uint32_t stride = 0;
        uint32_t row_bytes = 0;
        uint32_t count = 0;
        std::shared_ptr<const Make> make;

        uint64_t end() const { return static_cast<uint64_t>(first) + static_cast<uint64_t>(count - 1) * stride + row_bytes; }
        // the same place from the same source; how it is made follows from that
        bool operator==(const Rows &other) const {
            return source == other.source && first == other.first && stride == other.stride && row_bytes == other.row_bytes && count == other.count;
        }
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
        // reads out of them
        std::function<void(Address from, uint8_t *to, uint32_t size)> read;
    };

    struct Counters {
        uint64_t pictures = 0;
        uint64_t touched = 0; // pieces
        uint64_t bytes_touched = 0, bytes_at_once = 0; // copied
        uint64_t left = 0; // pictures that did not get into the mirror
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
            keep_order(rows);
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
        close(to_close);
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

    // The GPU has finished this picture, and only it has it: neither the guest nor the mirror. `id` names it until arrived(id).
    void leave(const Address id, const Address first, const uint32_t size) {
        const Rows rows{ nullptr, first, size, size, 1 };
        std::vector<std::shared_ptr<Piece>> to_close;
        {
            const std::lock_guard<std::mutex> lock(shared->mutex);
            if (!shared->running || size == 0)
                return;
            shared->counters.left++;
            const uint32_t page = shared->host.page_size;
            Missing picture{ id, align_down(first, page), align_down(rows.end() + page - 1, uint64_t{ page }), ++shared->last_missing };
            const auto known = std::find_if(shared->missing.begin(), shared->missing.end(), [&](const Missing &other) { return other.id == id; });
            if (known != shared->missing.end()) {
                // whoever waits for it already gets the newer one
                picture.number = known->number;
                *known = picture;
            }
            else
                shared->missing.push_back(picture);
            for_each_piece(rows, [&](const Address begin, const Address end) {
                const std::shared_ptr<Piece> piece = find_or_add(begin, end, true);
                if (!piece->closed) {
                    piece->closed = true;
                    piece->pending.clear();
                    to_close.push_back(piece);
                }
            });
        }
        close(to_close);
        shared->host.tell(first, size);
    }

    // Its rows have been given to defer() since: nobody has to wait for it any more
    void arrived(const Address id) {
        {
            const std::lock_guard<std::mutex> lock(shared->mutex);
            std::erase_if(shared->missing, [&](const Missing &picture) { return picture.id == id; });
        }
        shared->came.notify_all();
    }

    void nothing_missing() {
        {
            const std::lock_guard<std::mutex> lock(shared->mutex);
            shared->missing.clear();
        }
        shared->came.notify_all();
    }

    // The pictures on this page that only the GPU has
    std::vector<Address> missing_at(const Address address) const {
        const std::lock_guard<std::mutex> lock(shared->mutex);
        std::vector<Address> ids;
        for (const Missing &picture : shared->missing) {
            if (picture.begin <= address && address < picture.end)
                ids.push_back(picture.id);
        }
        return ids;
    }

    // Calls ask(ids) for those on this page and waits until they have come; false: not in time. Newer ones may be missing by then.
    template <typename Ask>
    bool fetch(const Address address, const std::chrono::milliseconds time, Ask &&ask) {
        std::unique_lock<std::mutex> lock(shared->mutex);
        std::vector<Address> ids;
        std::vector<uint64_t> numbers;
        for (const Missing &picture : shared->missing) {
            if (picture.begin <= address && address < picture.end) {
                ids.push_back(picture.id);
                numbers.push_back(picture.number);
            }
        }
        if (ids.empty())
            return true;
        lock.unlock();
        ask(ids);
        lock.lock();
        return shared->came.wait_for(lock, time, [&]() {
            return std::none_of(shared->missing.begin(), shared->missing.end(), [&](const Missing &picture) { return std::find(numbers.begin(), numbers.end(), picture.number) != numbers.end(); });
        });
    }

    // The places somebody has touched since the last call, at most `max_looks` of them
    std::vector<Address> take_looks() {
        if (!shared->any_looks.load(std::memory_order_relaxed))
            return {};
        const std::lock_guard<std::mutex> lock(shared->mutex);
        shared->any_looks.store(false, std::memory_order_relaxed);
        return std::exchange(shared->looks, {});
    }

    // The parts of [from, limit) where the mirror has what the guest would read, in order: the GPU has drawn them and nobody has touched them
    // since. Whoever needs them on the GPU takes them from there.
    std::vector<std::pair<uint64_t, uint64_t>> untouched(const uint64_t from, const uint64_t limit) const {
        const std::lock_guard<std::mutex> lock(shared->mutex);
        std::vector<std::pair<uint64_t, uint64_t>> drawn, made;
        for (const auto &[key, piece] : shared->pieces) {
            if (!piece->closed || piece->begin >= limit || piece->end <= from)
                continue;
            for (const Rows &rows : piece->pending) {
                const uint64_t begin = std::max({ from, uint64_t{ rows.first }, uint64_t{ piece->begin } }), end = std::min({ limit, rows.end(), uint64_t{ piece->end } });
                if (begin >= end)
                    continue;
                if (rows.make)
                    made.emplace_back(begin, end);
                else if (rows.stride == rows.row_bytes || rows.count == 1)
                    drawn.emplace_back(begin, end);
            }
        }
        std::sort(drawn.begin(), drawn.end());
        std::vector<std::pair<uint64_t, uint64_t>> parts;
        for (const auto &[begin, end] : drawn) {
            if (!parts.empty() && begin <= parts.back().second)
                parts.back().second = std::max(parts.back().second, end);
            else
                parts.emplace_back(begin, end);
        }
        for (const auto &[begin, end] : made) {
            std::vector<std::pair<uint64_t, uint64_t>> rest;
            for (const auto &part : parts) {
                if (part.first < std::min(part.second, begin))
                    rest.emplace_back(part.first, std::min(part.second, begin));
                if (std::max(part.first, end) < part.second)
                    rest.emplace_back(std::max(part.first, end), part.second);
            }
            parts = std::move(rest);
        }
        return parts;
    }

    // What the guest would read there, without opening anything: that the emulator looks says nothing about the game.
    // `guest`: where the guest's memory at `first` is
    void read(const Address first, const uint32_t size, const uint8_t *guest, uint8_t *to) const {
        std::vector<std::pair<uint64_t, uint64_t>> done;
        {
            const std::lock_guard<std::mutex> lock(shared->mutex);
            std::vector<const Piece *> closed;
            for (const auto &[key, piece] : shared->pieces) {
                if (piece->closed && piece->begin < uint64_t{ first } + size && piece->end > first)
                    closed.push_back(piece.get());
            }
            // the guest's own bytes of all of them before the pictures of any
            for (const Piece *piece : closed) {
                const uint64_t begin = std::max(piece->begin, first), end = std::min<uint64_t>(piece->end, uint64_t{ first } + size);
                done.emplace_back(begin, end);
                const bool all_drawn = std::any_of(piece->pending.begin(), piece->pending.end(),
                    [&](const Rows &rows) { return rows.first <= begin && rows.end() >= end && rows.stride == rows.row_bytes; });
                if (!all_drawn)
                    shared->host.read(static_cast<Address>(begin), to + (begin - first), static_cast<uint32_t>(end - begin));
            }
            for (const Piece *piece : closed) {
                for (const Rows &rows : piece->pending)
                    shared->for_each_part(rows, std::max(piece->begin, first), std::min<uint64_t>(piece->end, uint64_t{ first } + size),
                        [&](const uint64_t at, const uint8_t *from, const uint32_t bytes) { copy_from_shared(to + (at - first), from, bytes); });
            }
        }
        // the rest may be watched by others, and is read like by anybody
        std::sort(done.begin(), done.end());
        done.emplace_back(uint64_t{ first } + size, uint64_t{ first } + size);
        uint64_t at = first;
        for (const auto &[begin, end] : done) {
            if (at < begin)
                std::memcpy(to + (at - first), guest + (at - first), begin - at);
            at = std::max(at, end);
        }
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
        shared->missing.clear();
        shared->came.notify_all();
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
    static constexpr size_t max_looks = 256;

private:
    struct Piece {
        Address begin = 0, end = 0;
        bool closed = false;
        std::vector<Rows> pending;
        uint32_t touched_in_a_row = 0;
        uint32_t copy_at_once = 0;
    };

    struct Missing {
        Address id = 0;
        uint64_t begin = 0, end = 0; // whole pages
        uint64_t number = 0;
    };

    struct Shared {
        mutable std::mutex mutex;
        std::condition_variable came;
        std::vector<Missing> missing;
        uint64_t last_missing = 0;
        std::vector<Address> looks;
        std::atomic<bool> any_looks{ false };
        bool running = false;
        Host host;
        std::unordered_map<uint64_t, std::shared_ptr<Piece>> pieces; // by begin and end
        Counters counters;

        // writes the part of the rows that lies in [begin, end) to the guest
        uint64_t copy(const Rows &rows, const uint64_t begin, const uint64_t end) const {
            uint64_t copied = 0;
            for_each_part(rows, begin, end, [&](const uint64_t to, const uint8_t *from, const uint32_t size) {
                host.write(static_cast<Address>(to), from, size);
                copied += size;
            });
            return copied;
        }

        // f(address, bytes, size) for the part of the rows that lies in [begin, end)
        template <typename F>
        void for_each_part(const Rows &rows, const uint64_t begin, const uint64_t end, F &&f) const {
            uint64_t source_first = rows.first;
            const uint8_t *source = rows.source;
            if (rows.make) {
                const uint64_t first_row = begin > rows.first ? (begin - rows.first) / rows.stride : 0;
                const uint64_t end_row = end > rows.first ? std::min<uint64_t>((end - rows.first + rows.stride - 1) / rows.stride, rows.count) : 0;
                if (first_row >= end_row)
                    return;
                thread_local std::vector<uint8_t> made;
                made.resize((end_row - first_row) * rows.stride);
                (*rows.make)(made.data(), static_cast<uint32_t>(first_row), static_cast<uint32_t>(end_row - first_row));
                source = made.data();
                source_first = rows.first + first_row * rows.stride;
            }
            const auto part = [&](const uint64_t first, const uint64_t last) {
                const uint64_t from = std::max(first, begin), to = std::min(last, end);
                if (from < to)
                    f(from, source + (from - source_first), static_cast<uint32_t>(to - from));
            };
            if (rows.stride == rows.row_bytes || rows.count == 1) {
                part(rows.first, rows.end());
                return;
            }
            for (uint64_t row = begin > rows.first ? (begin - rows.first) / rows.stride : 0; row < rows.count; row++) {
                const uint64_t first = rows.first + row * rows.stride;
                if (first >= end)
                    break;
                part(first, first + rows.row_bytes);
            }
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
            if (looks.size() < max_looks)
                looks.push_back(address);
            any_looks.store(true, std::memory_order_relaxed);
        }
    };

    // Not under the lock: a fault holds the one of the memory when it comes here. Until the pages are closed the guest sees what was there
    // before, which is right, as it has not been told yet that the GPU is ready.
    void close(const std::vector<std::shared_ptr<Piece>> &pieces) {
        for (const std::shared_ptr<Piece> &piece : pieces) {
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
    }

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

    // Pieces at the ends of two pictures can overlap without being the same. From one mirror it does not matter which is copied last,
    // but bytes that are made have to come in the order they were drawn.
    void keep_order(const Rows &rows) {
        made_rows = made_rows || rows.make;
        if (!made_rows)
            return;
        std::vector<const Piece *> own;
        for_each_piece(rows, [&](const Address begin, const Address end) {
            if (const auto found = shared->pieces.find(static_cast<uint64_t>(begin) << 32 | end); found != shared->pieces.end())
                own.push_back(found->second.get());
        });
        for (const auto &[key, piece] : shared->pieces) {
            if (!piece->closed || piece->begin >= rows.end() || piece->end <= rows.first || std::find(own.begin(), own.end(), piece.get()) != own.end())
                continue;
            if (rows.make || std::any_of(piece->pending.begin(), piece->pending.end(), [](const Rows &old) { return old.make != nullptr; }))
                shared->copy_pending(*piece);
        }
    }

    // False: to be copied now
    bool remember(Piece &piece, const Rows &rows) {
        if (piece.closed) {
            // nobody has looked since the last time
            piece.touched_in_a_row = 0;
            // the newest comes last, and what it covers is not needed any more
            if (rows.stride == rows.row_bytes && rows.first <= piece.begin && rows.end() >= piece.end)
                piece.pending.clear();
            else
                std::erase(piece.pending, rows);
            if (piece.pending.size() == max_pending)
                shared->copy_pending(piece);
            piece.pending.push_back(rows);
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

    // `always`: beyond max_pieces too
    std::shared_ptr<Piece> find_or_add(const Address begin, const Address end, const bool always = false) {
        auto &pieces = shared->pieces;
        const uint64_t key = static_cast<uint64_t>(begin) << 32 | end;
        if (const auto found = pieces.find(key); found != pieces.end())
            return found->second;
        if (pieces.size() >= max_pieces) {
            // an open one has nothing to copy
            std::erase_if(pieces, [](const auto &entry) { return !entry.second->closed; });
            if (pieces.size() >= max_pieces && !always)
                return nullptr;
        }
        return pieces.emplace(key, std::make_shared<Piece>(Piece{ begin, end })).first->second;
    }

    bool made_rows = false; // there have been some
    std::shared_ptr<Shared> shared = std::make_shared<Shared>();
};

} // namespace renderer::vulkan
