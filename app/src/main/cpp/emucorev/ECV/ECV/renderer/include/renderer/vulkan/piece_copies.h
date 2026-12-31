// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <utility>

namespace renderer::vulkan {

// For a GPU that has its own copy of the guest's memory: the copies of the uniform buffers that programs store to, and of the long ones
// (from 64 KiB on). The length of such a buffer says how far a program could reach, not what the game keeps there: Ukiyo no Roushi
// declares 128 KiB for each of its characters, one behind the other, Killzone 17 MiB. So the memory is watched in pieces that all these
// buffers share, and only a piece the game has written to is copied again. What the GPU has stored stays: of a page that programs may
// store to only the bytes are copied that the game has changed since the last time.
// Render thread only, but for the flag of a piece, which whoever writes to it sets.
class PieceCopies {
public:
    static constexpr uint32_t long_buffer = 64 * 1024;
    static constexpr uint32_t piece_bits = 16, page_bits = 12;
    static constexpr uint32_t piece_size = 1u << piece_bits, page_size = 1u << page_bits;
    static constexpr uint32_t pages_of_a_piece = piece_size / page_size;
    using Written = std::shared_ptr<std::atomic<bool>>;

    // One block of memory that the GPU has a copy of
    struct Mapped {
        uint64_t first, end; // guest addresses
        const uint8_t *guest;
        uint8_t *copy;
    };

    // Brings the copy of [address, address + size), which lies in the block, up to date, once a scene. stored: a program may store there.
    // close(piece address, size, written): from then on the first write of the game to the piece sets `written`. Returns the bytes copied.
    template <typename Close>
    uint64_t bring(const uint32_t address, const uint32_t size, const bool stored, const Mapped &mapped, const uint32_t scene, Close &&close) {
        Asked &asked = recent[(address >> 4) * 0x9E3779B1u >> 26];
        if (size == 0 || (asked.address == address && asked.size >= size && asked.scene == scene && (asked.stored || !stored)))
            return 0;
        asked = { address, size, scene, stored };
        uint64_t bytes = 0;
        const uint64_t last = (uint64_t{ address } + size - 1) >> page_bits;
        for (uint64_t page = address >> page_bits; page <= last;) {
            const uint32_t number = static_cast<uint32_t>(page >> (piece_bits - page_bits));
            const uint32_t wanted = pages(page, last);
            page += std::popcount(wanted);
            Piece &piece = pieces[number];
            if (!piece.written)
                piece.written = std::make_shared<std::atomic<bool>>(true);
            const uint64_t begin = uint64_t{ number } << piece_bits;
            if (piece.written->load(std::memory_order_acquire)) {
                piece.copied = 0;
                // first the watch, then the copy: a write in between is seen
                piece.written->store(false, std::memory_order_release);
                const uint64_t watch_begin = std::max(begin, mapped.first), watch_end = std::min(begin + piece_size, mapped.end);
                close(static_cast<uint32_t>(watch_begin), static_cast<uint32_t>(watch_end - watch_begin), piece.written);
            }
            if (stored && !piece.seen)
                piece.seen = std::make_unique<uint8_t[]>(piece_size);
            // a page that is stored to for the first time is copied once more: now it is known what the game has there
            uint32_t missing = wanted & ~(stored ? piece.copied & piece.known : piece.copied);
            for (; missing != 0; missing &= missing - 1) {
                const uint32_t bit = missing & (0u - missing), offset = std::countr_zero(missing) << page_bits;
                const uint64_t from = std::max(begin + offset, mapped.first), to = std::min(begin + offset + page_size, mapped.end);
                const uint8_t *const guest = mapped.guest + (from - mapped.first);
                uint8_t *const copy = mapped.copy + (from - mapped.first);
                const uint32_t length = static_cast<uint32_t>(to - from);
                if (piece.known & bit) {
                    bytes += copy_changed(guest, piece.seen.get() + (from - begin), copy, length);
                    continue;
                }
                std::memcpy(copy, guest, length);
                bytes += length;
                if (stored) {
                    std::memcpy(piece.seen.get() + (from - begin), copy, length);
                    piece.known |= bit;
                }
            }
            piece.copied |= wanted;
        }
        return bytes;
    }

    // All of the range is watched here: whoever reads it takes it from here, a second copy would wipe out what the GPU has stored
    bool holds(const uint32_t address, const uint32_t size) const {
        if (pieces.empty() || size == 0)
            return false;
        const uint64_t last = (uint64_t{ address } + size - 1) >> page_bits;
        for (uint64_t page = address >> page_bits; page <= last;) {
            const auto piece = pieces.find(static_cast<uint32_t>(page >> (piece_bits - page_bits)));
            const uint32_t wanted = pages(page, last);
            if (piece == pieces.end() || (piece->second.copied & wanted) != wanted)
                return false;
            page += std::popcount(wanted);
        }
        return true;
    }

    // The memory leaves the GPU
    void forget(const uint64_t begin, const uint64_t end) {
        std::erase_if(pieces, [&](const auto &piece) {
            const uint64_t address = uint64_t{ piece.first } << piece_bits;
            return address < end && begin < address + piece_size;
        });
        recent = {};
    }

    // A long buffer that begins inside a picture of the GPU (Killzone reads its scene as memory, one buffer for each of four rows, all as
    // long as if the picture went on for ever). `picture`: its first bytes, which are the picture's. `behind`: what follows until the next
    // picture is the game's memory again. picture_end, next_picture: guest addresses
    struct PictureReach {
        uint32_t picture = 0, behind = 0;
    };
    static constexpr PictureReach picture_reach(const uint32_t address, const uint32_t size, const uint64_t picture_end, const uint64_t next_picture) {
        if (picture_end <= address)
            return {};
        const uint32_t picture = static_cast<uint32_t>(std::min<uint64_t>(size, picture_end - address));
        const uint64_t room = next_picture > picture_end ? next_picture - picture_end : 0;
        return { picture, static_cast<uint32_t>(std::min<uint64_t>(size - picture, room)) };
    }

private:
    static uint64_t copy_changed(const uint8_t *guest, uint8_t *seen, uint8_t *copy, const uint32_t length) {
        constexpr uint32_t step = 16; // no smaller than what a store and a write of the game can share
        uint64_t bytes = 0;
        if (std::memcmp(guest, seen, length) == 0)
            return 0;
        for (uint32_t i = 0; i < length; i += step) {
            const uint32_t part = std::min(step, length - i);
            if (std::memcmp(guest + i, seen + i, part) == 0)
                continue;
            std::memcpy(seen + i, guest + i, part);
            std::memcpy(copy + i, seen + i, part);
            bytes += part;
        }
        return bytes;
    }
    // the pages [page, last] that lie in the piece of the first one
    static uint32_t pages(const uint64_t page, const uint64_t last) {
        const uint32_t from = static_cast<uint32_t>(page % pages_of_a_piece);
        const uint32_t to = static_cast<uint32_t>(std::min<uint64_t>(from + (last - page), pages_of_a_piece - 1));
        return (2u << to) - (1u << from);
    }
    struct Piece {
        Written written; // the game has written to it since it was closed, or it never was closed
        uint32_t copied = 0; // pages
        uint32_t known = 0; // pages that programs may store to: `seen` is what the game had there
        std::unique_ptr<uint8_t[]> seen;
    };
    struct Asked {
        uint32_t address = 0, size = 0, scene = 0;
        bool stored = false;
    };
    std::unordered_map<uint32_t, Piece> pieces;
    std::array<Asked, 64> recent{};
};

} // namespace renderer::vulkan
