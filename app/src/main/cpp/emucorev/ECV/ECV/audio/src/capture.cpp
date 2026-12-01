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

#include "audio/capture.h"

#include "util/log.h"

#include <aaudio/AAudio.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>

namespace audio_capture {

struct Stream {
    AAudioStream *stream = nullptr;
    std::mutex mutex;
    std::vector<int16_t> ring;
    size_t head = 0;
    size_t size = 0;
};

namespace {

aaudio_data_callback_result_t data_callback(AAudioStream *, void *user, void *audio, int32_t frames) {
    auto *capture = static_cast<Stream *>(user);
    const auto *samples = static_cast<const int16_t *>(audio);
    const std::lock_guard lock(capture->mutex);
    const size_t capacity = capture->ring.size();
    size_t count = static_cast<size_t>(frames);
    if (count > capacity) {
        samples += count - capacity;
        count = capacity;
    }
    // A reader that fell behind loses the oldest audio, not the newest.
    if (count > capacity - capture->size) {
        const size_t drop = count - (capacity - capture->size);
        capture->head = (capture->head + drop) % capacity;
        capture->size -= drop;
    }
    const size_t tail = (capture->head + capture->size) % capacity;
    const size_t first = std::min(count, capacity - tail);
    std::memcpy(&capture->ring[tail], samples, first * sizeof(int16_t));
    std::memcpy(&capture->ring[0], samples + first, (count - first) * sizeof(int16_t));
    capture->size += count;
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

AAudioStream *open_input(int freq, int device_id, Stream *capture) {
    AAudioStreamBuilder *builder = nullptr;
    if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK || !builder)
        return nullptr;
    AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_INPUT);
    AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setSampleRate(builder, freq);
    AAudioStreamBuilder_setChannelCount(builder, 1);
    AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    if (device_id > 0)
        AAudioStreamBuilder_setDeviceId(builder, device_id);
    AAudioStreamBuilder_setDataCallback(builder, data_callback, capture);
    AAudioStream *stream = nullptr;
    const aaudio_result_t result = AAudioStreamBuilder_openStream(builder, &stream);
    AAudioStreamBuilder_delete(builder);
    if (result != AAUDIO_OK) {
        LOG_WARN("AudioIn: cannot open the capture stream ({} Hz, device {}): {}", freq, device_id, AAudio_convertResultToText(result));
        return nullptr;
    }
    return stream;
}

} // namespace

Stream *open(int freq, int device_id) {
    auto capture = std::make_unique<Stream>();
    capture->ring.assign(static_cast<size_t>(freq) * 2, 0); // two seconds
    capture->stream = open_input(freq, device_id, capture.get());
    if (!capture->stream && device_id > 0) {
        // The chosen device vanished (unplugged USB / Bluetooth): fall back to the system default.
        LOG_WARN("AudioIn: input device {} unavailable, using the default", device_id);
        capture->stream = open_input(freq, 0, capture.get());
    }
    if (!capture->stream)
        return nullptr;
    if (AAudioStream_requestStart(capture->stream) != AAUDIO_OK) {
        AAudioStream_close(capture->stream);
        return nullptr;
    }
    return capture.release();
}

void destroy(Stream *capture) {
    if (!capture)
        return;
    if (capture->stream) {
        AAudioStream_requestStop(capture->stream);
        AAudioStream_close(capture->stream); // waits for the callback to finish
    }
    delete capture;
}

size_t read(Stream *capture, int16_t *dst, size_t max_samples) {
    const std::lock_guard lock(capture->mutex);
    const size_t count = std::min(max_samples, capture->size);
    const size_t first = std::min(count, capture->ring.size() - capture->head);
    std::memcpy(dst, &capture->ring[capture->head], first * sizeof(int16_t));
    std::memcpy(dst + first, &capture->ring[0], (count - first) * sizeof(int16_t));
    capture->head = (capture->head + count) % capture->ring.size();
    capture->size -= count;
    return count;
}

} // namespace audio_capture

MonoFeed::MonoFeed(int source_rate, int target_rate)
    : source_rate(source_rate)
    , target_rate(target_rate) {}

void MonoFeed::set_source_rate(int rate) {
    if (rate == source_rate)
        return;
    source_rate = rate;
    input.clear();
    position = 0.0;
}

void MonoFeed::put(const int16_t *samples, size_t count) {
    input.insert(input.end(), samples, samples + count);
    convert();
}

void MonoFeed::convert() {
    if (source_rate <= 0 || target_rate <= 0)
        return;
    const double step = static_cast<double>(source_rate) / target_rate;
    for (;;) {
        const double end = position + step;
        const size_t last = static_cast<size_t>(std::ceil(end - 1e-9));
        if (last > input.size())
            break;
        double sum = 0.0;
        for (size_t i = static_cast<size_t>(position); i < last; ++i) {
            const double lo = std::max(position, static_cast<double>(i));
            const double hi = std::min(end, static_cast<double>(i) + 1.0);
            if (hi > lo)
                sum += input[i] * (hi - lo);
        }
        output.push_back(static_cast<int16_t>(std::clamp(std::lround(sum / step), -32768L, 32767L)));
        position = end;
    }
    const size_t consumed = std::min(static_cast<size_t>(position), input.size());
    if (consumed > 0) {
        input.erase(input.begin(), input.begin() + static_cast<std::ptrdiff_t>(consumed));
        position -= static_cast<double>(consumed);
    }
}

size_t MonoFeed::get(void *dst, size_t bytes) {
    const size_t samples = std::min(bytes / sizeof(int16_t), output.size() - output_head);
    std::memcpy(dst, &output[output_head], samples * sizeof(int16_t));
    output_head += samples;
    if (output_head == output.size()) {
        output.clear();
        output_head = 0;
    } else if (output_head > 65536) {
        output.erase(output.begin(), output.begin() + static_cast<std::ptrdiff_t>(output_head));
        output_head = 0;
    }
    return samples * sizeof(int16_t);
}

void MonoFeed::clear() {
    output.clear();
    output_head = 0;
}
