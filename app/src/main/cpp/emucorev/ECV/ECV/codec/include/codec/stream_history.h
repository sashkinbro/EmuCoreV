// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

#pragma once

// What a video decoder has been given since the last picture that needs no other one. The reference pictures inside a decoder
// cannot be saved; a new decoder that is given the same data again has the same pictures. Free of FFmpeg, for the host tests.
//
// A game gives the headers of a stream (H.264: SPS and PPS) often only once, at its beginning: they are kept apart.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

struct StreamHistory {
    struct Unit {
        uint64_t pts = ~0ull;
        uint64_t dts = ~0ull;
        std::vector<uint8_t> data;
        bool operator==(const Unit &) const = default;
    };
    // Films have a complete picture every few seconds. A stream without any is not kept for ever.
    static constexpr size_t max_units = 2000;
    static constexpr size_t max_bytes = 64u << 20;
    static constexpr size_t max_headers = 64;

    std::vector<std::vector<uint8_t>> headers; // in the order they came, each with its start code
    std::deque<Unit> units; // the first one can be decoded alone

    void add(bool mpeg4, const uint8_t *data, size_t size, uint64_t pts, uint64_t dts) {
        const Start start = mpeg4 ? look_mpeg4(data, size) : look_h264(data, size);
        if (start == Start::clean) {
            forget_pictures();
        } else if (start == Start::open) {
            // The pictures around it may still need those before it: one more start is kept.
            if (last_start) {
                for (size_t i = 0; i < last_start; i++)
                    drop_first();
            }
            last_start = units.size();
        } else if (units.empty()) {
            return; // nothing can be decoded before the first complete picture
        }
        units.push_back({ pts, dts, { data, data + size } });
        bytes += size;
        if (units.size() > max_units || bytes > max_bytes)
            forget_pictures();
    }

    // The decoder was emptied; the headers stay in it.
    void forget_pictures() {
        units.clear();
        bytes = 0;
        last_start = 0;
    }

private:
    enum class Start { none, open, clean };
    size_t bytes = 0;
    size_t last_start = 0;

    void drop_first() {
        bytes -= units.front().data.size();
        units.pop_front();
    }

    static size_t next_code(const uint8_t *data, size_t size, size_t at) { // of 00 00 01, or size
        for (; at + 3 <= size; at++)
            if (data[at + 2] > 1)
                at += 2;
            else if (!data[at] && !data[at + 1] && data[at + 2] == 1)
                return at;
        return size;
    }

    void keep_header(const uint8_t *data, size_t from, size_t to) {
        while (to > from && !data[to - 1])
            to--; // zeros before the next start code
        std::vector<uint8_t> header(data + from, data + to);
        std::erase(headers, header);
        headers.push_back(std::move(header));
        if (headers.size() > max_headers)
            headers.erase(headers.begin());
    }

    struct Bits { // enough for the first fields of a slice
        const uint8_t *data;
        size_t size, at = 0;
        uint32_t bit() {
            const uint32_t value = at / 8 < size ? data[at / 8] >> (7 - at % 8) & 1 : 1;
            at++;
            return value;
        }
        uint32_t golomb() {
            uint32_t zeros = 0, value = 0;
            while (!bit() && zeros < 31)
                zeros++;
            for (uint32_t i = 0; i < zeros; i++)
                value = value << 1 | bit();
            return (1u << zeros) - 1 + value;
        }
    };

    static bool recovery_point(const uint8_t *data, size_t size) { // among the messages of a SEI unit
        size_t at = 0;
        while (at + 2 < size) {
            uint32_t type = 0, length = 0;
            for (uint32_t *value : { &type, &length }) {
                while (at < size && data[at] == 0xFF)
                    *value += data[at++];
                if (at >= size)
                    return false;
                *value += data[at++];
            }
            if (type == 6)
                return true;
            at += length;
        }
        return false;
    }

    Start look_h264(const uint8_t *data, size_t size) {
        Start start = Start::none;
        for (size_t at = next_code(data, size, 0); at + 3 < size;) {
            const size_t body = at + 4, type = data[at + 3] & 0x1F;
            if (type == 1 || type == 5) { // the picture itself: all its headers were before it
                Bits bits{ data + body, size - body };
                if (bits.golomb()) // first_mb_in_slice: the rest of a picture that came in pieces
                    return Start::none;
                const uint32_t slice = bits.golomb();
                return type == 5 ? Start::clean : slice == 2 || slice == 7 ? Start::open
                                                                           : start;
            }
            const size_t next = next_code(data, size, body);
            if (type == 7 || type == 8)
                keep_header(data, at, next);
            else if (type == 6 && recovery_point(data + body, next - body))
                start = Start::open;
            at = next;
        }
        return start;
    }

    Start look_mpeg4(const uint8_t *data, size_t size) {
        bool header = false;
        for (size_t at = next_code(data, size, 0); at + 3 < size; at = next_code(data, size, at + 3)) {
            const uint8_t code = data[at + 3];
            header |= code >= 0x20 && code <= 0x2F; // video_object_layer
            if (code != 0xB6)
                continue;
            if (header) {
                headers.clear();
                keep_header(data, 0, at);
            }
            return at + 4 < size && data[at + 4] >> 6 == 0 ? Start::open : Start::none;
        }
        if (header) {
            headers.clear();
            keep_header(data, 0, size);
        }
        return Start::none;
    }
};
