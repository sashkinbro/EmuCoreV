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

#include <cstddef>
#include <cstdint>
#include <vector>

// Host microphone capture: mono signed 16-bit PCM from an AAudio input stream.
namespace audio_capture {

struct Stream;

// Opens and starts a capture at freq Hz from the given AudioDeviceInfo id (0 = system default; an unavailable
// device falls back to the default). Null when no capture device can be opened.
Stream *open(int freq, int device_id);
void destroy(Stream *stream);
// Pops up to max_samples captured samples; returns how many were available (0 when nothing arrived).
size_t read(Stream *stream, int16_t *dst, size_t max_samples);

} // namespace audio_capture

// Converts a mono 16-bit stream from one sample rate to another by averaging the source over each output sample's
// span (the guest's microphone ports run at 16 kHz or 48 kHz, the capture at the highest rate an open port needs).
class MonoFeed {
public:
    MonoFeed(int source_rate, int target_rate);

    void set_source_rate(int source_rate);
    void put(const int16_t *samples, size_t count);
    // Bytes of converted audio ready to be read.
    size_t available_bytes() const { return (output.size() - output_head) * sizeof(int16_t); }
    // Copies up to bytes of converted audio; returns the number of bytes copied.
    size_t get(void *dst, size_t bytes);
    void clear();

private:
    void convert();

    int source_rate;
    int target_rate;
    // Source samples not fully consumed, and the position of the next output sample's start inside them.
    std::vector<int16_t> input;
    double position = 0.0;
    std::vector<int16_t> output;
    size_t output_head = 0;
};
