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

#include "audio/impl/aaudio_audio.h"

#include "util/log.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

#ifdef ECV_ORACLE
#include <ecv_lab.h> // oracle: lab audio metrics (debug builds only)
#endif

namespace {

constexpr uint32_t kSnapshotMagic = 0x31514141; // "AAQ1"
constexpr uint32_t kLegacySnapshotVersion = 1; // the previous queue adapter's blob starts with this version
constexpr size_t kMaxSnapshotBytes = 16u * 1024u * 1024u;
constexpr size_t kLegacyMinBytes = 64;

// Playback queue limit in frames: the guest is held back above it, a backlog above four times it is dropped.
int threshold_samples() {
    return 4 * AAudioAdapter::device_buffer_samples;
}

void put_u32(std::vector<uint8_t> &bytes, uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8)
        bytes.push_back(static_cast<uint8_t>(value >> shift));
}

bool get_u32(const std::vector<uint8_t> &bytes, size_t offset, uint32_t &value) {
    if (offset > bytes.size() || bytes.size() - offset < 4)
        return false;
    value = 0;
    for (unsigned shift = 0; shift < 32; shift += 8)
        value |= static_cast<uint32_t>(bytes[offset + shift / 8]) << shift;
    return true;
}

aaudio_data_callback_result_t data_callback(AAudioStream *, void *user, void *audio, int32_t frames) {
    auto *port = static_cast<AAudioOutPort *>(user);
    port->adapter->on_device_pull(*port, audio, frames);
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

void error_callback(AAudioStream *, void *user, aaudio_result_t error) {
    auto *port = static_cast<AAudioOutPort *>(user);
    if (error == AAUDIO_ERROR_DISCONNECTED)
        port->stream_lost.store(true, std::memory_order_release);
}

} // namespace

bool validate_aaudio_snapshot(const std::vector<uint8_t> &state) {
    uint32_t first = 0;
    if (state.empty() || state.size() > kMaxSnapshotBytes + 256 || !get_u32(state, 0, first))
        return false;
    if (first == kSnapshotMagic) {
        uint32_t bytes = 0;
        return get_u32(state, 4, bytes) && state.size() >= 8 && bytes == state.size() - 8;
    }
    // The previous queue adapter's blob: only its envelope can be checked, its queued audio is not restored.
    return first == kLegacySnapshotVersion && state.size() >= kLegacyMinBytes;
}

AAudioOutPort::~AAudioOutPort() {
    if (stream) {
        AAudioStream_requestStop(stream);
        AAudioStream_close(stream);
    }
}

size_t AAudioOutPort::queued_bytes() {
    const std::lock_guard lock(queue_mutex);
    return ring_size;
}

void AAudioOutPort::clear_queue() {
    const std::lock_guard lock(queue_mutex);
    ring_head = 0;
    ring_size = 0;
}

bool AAudioOutPort::push(const void *data, size_t bytes) {
    const std::lock_guard lock(queue_mutex);
    if (bytes > ring.size() - ring_size)
        return false;
    const size_t tail = (ring_head + ring_size) % ring.size();
    const auto *src = static_cast<const uint8_t *>(data);
    const size_t first = std::min(bytes, ring.size() - tail);
    std::memcpy(&ring[tail], src, first);
    std::memcpy(&ring[0], src + first, bytes - first);
    ring_size += bytes;
    return true;
}

size_t AAudioOutPort::pop(uint8_t *dst, size_t bytes) {
    const std::lock_guard lock(queue_mutex);
    bytes = std::min(bytes, ring_size);
    const size_t first = std::min(bytes, ring.size() - ring_head);
    std::memcpy(dst, &ring[ring_head], first);
    std::memcpy(dst + first, &ring[0], bytes - first);
    ring_head = (ring_head + bytes) % ring.size();
    ring_size -= bytes;
    return bytes;
}

AAudioAdapter::AAudioAdapter(AudioState &audio_state)
    : AudioAdapter(audio_state) {}

AAudioAdapter::~AAudioAdapter() {
    stream_worker->finish();
}

bool AAudioAdapter::init() {
    AAudioStreamBuilder *probe = nullptr;
    if (AAudio_createStreamBuilder(&probe) != AAUDIO_OK || !probe) {
        LOG_ERROR("AAudio is unavailable");
        return false;
    }
    AAudioStreamBuilder_delete(probe);
    return true;
}

AAudioStream *AAudioAdapter::open_stream(AAudioOutPort &port) {
    AAudioStreamBuilder *builder = nullptr;
    if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK || !builder) {
        LOG_ERROR("AAudio: cannot create a stream builder");
        return nullptr;
    }
    AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setSampleRate(builder, port.stream_freq);
    AAudioStreamBuilder_setChannelCount(builder, port.channels);
    AAudioStreamBuilder_setUsage(builder, AAUDIO_USAGE_GAME);
    AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    // AAudio needs a capacity of at least twice the data callback size.
    AAudioStreamBuilder_setFramesPerDataCallback(builder, device_buffer_samples);
    AAudioStreamBuilder_setBufferCapacityInFrames(builder, 2 * device_buffer_samples);
    AAudioStreamBuilder_setDataCallback(builder, data_callback, &port);
    AAudioStreamBuilder_setErrorCallback(builder, error_callback, &port);

    AAudioStream *stream = nullptr;
    const aaudio_result_t result = AAudioStreamBuilder_openStream(builder, &stream);
    AAudioStreamBuilder_delete(builder);
    if (result != AAUDIO_OK || !stream) {
        LOG_ERROR("AAudio: cannot open an output stream ({} Hz, {} ch): {}", port.stream_freq, port.channels, AAudio_convertResultToText(result));
        return nullptr;
    }
    return stream;
}

void AAudioAdapter::open_stream_later(const std::shared_ptr<AAudioOutPort> &opened) {
    stream_worker->post([this, weak = std::weak_ptr(opened)] {
        const auto port = weak.lock();
        if (!port)
            return;
        AAudioStream *old = nullptr;
        {
            const std::lock_guard lock(port->stream_mutex);
            old = std::exchange(port->stream, nullptr);
        }
        if (old) {
            AAudioStream_requestStop(old);
            AAudioStream_close(old);
        }
        port->last_xruns.store(0, std::memory_order_relaxed);
        AAudioStream *const stream = open_stream(*port);
        if (!stream) {
            // Retried with the next grain; a missing device stays silent without blocking the guest.
            port->stream_lost.store(true, std::memory_order_release);
            return;
        }
        if (old)
            LOG_INFO("AAudio: output stream re-created after a route change");
        // switch_state() sets `paused` before it takes the lock: whoever comes second applies the last state
        const std::lock_guard lock(port->stream_mutex);
        port->stream = stream;
        if (!paused.load())
            request_state(*port, false);
    });
}

void AAudioAdapter::request_state(AAudioOutPort &port, bool pause) {
    if (!port.stream)
        return;
    const aaudio_result_t result = pause ? AAudioStream_requestPause(port.stream) : AAudioStream_requestStart(port.stream);
    if (result != AAUDIO_OK)
        LOG_WARN("AAudio: cannot {} the stream: {}", pause ? "pause" : "start", AAudio_convertResultToText(result));
}

void AAudioAdapter::switch_state(const bool pause) {
    paused.store(pause);
    std::vector<std::shared_ptr<AAudioOutPort>> live;
    {
        const std::lock_guard lock(ports_mutex);
        std::erase_if(ports, [](const std::weak_ptr<AAudioOutPort> &weak) { return weak.expired(); });
        for (const auto &weak : ports)
            if (auto port = weak.lock())
                live.push_back(std::move(port));
    }
    for (const auto &port : live) {
        const std::lock_guard lock(port->stream_mutex);
        request_state(*port, pause);
    }
}

AudioOutPortPtr AAudioAdapter::open_port(int nb_channels, int freq, int nb_sample) {
    auto port = open_port_for_restore(nb_channels, freq, nb_sample);
    if (!port)
        return nullptr;
    switch_state(false);
    return port;
}

AudioOutPortPtr AAudioAdapter::open_port_for_restore(int nb_channels, int freq, int nb_sample) {
    if (nb_channels < 1 || nb_channels > 2 || freq <= 0 || nb_sample <= 0)
        return nullptr;
    const std::shared_ptr<AAudioOutPort> port(new AAudioOutPort, [worker = stream_worker](AAudioOutPort *released) {
        worker->post([released] { delete released; });
    });
    port->adapter = this;
    port->channels = nb_channels;
    port->stream_freq = freq;
    port->frame_bytes = nb_channels * static_cast<int>(sizeof(int16_t));
    port->len_microseconds = (nb_sample * 1'000'000ULL) / freq;
    port->len_bytes = nb_sample * nb_channels * sizeof(int16_t);
    // Room for a backlog just below the drop limit plus one more grain.
    const size_t frames = 4 * static_cast<size_t>(threshold_samples()) + static_cast<size_t>(nb_sample);
    port->ring.assign(frames * static_cast<size_t>(port->frame_bytes), 0);
    {
        const std::lock_guard lock(ports_mutex);
        ports.push_back(port);
    }
    open_stream_later(port);
    return port;
}

void AAudioAdapter::on_device_pull(AAudioOutPort &port, void *audio, int32_t frames) {
    const size_t wanted = static_cast<size_t>(frames) * static_cast<size_t>(port.frame_bytes);
    auto *dst = static_cast<uint8_t *>(audio);
#ifdef ECV_ORACLE
    ecv::oracle::lab::audio_pull(&port, static_cast<int>(port.queued_bytes() / static_cast<size_t>(port.frame_bytes)),
        device_buffer_samples, port.stream_freq);
#endif
    const size_t got = port.pop(dst, wanted);
    if (got < wanted)
        std::memset(dst + got, 0, wanted - got);

    const float left = port.gain_left.load(std::memory_order_relaxed), right = port.gain_right.load(std::memory_order_relaxed);
    if ((left != 1.0f || right != 1.0f) && got > 0) {
        auto *samples = reinterpret_cast<int16_t *>(dst);
        const size_t count = got / sizeof(int16_t);
        // a port with one channel sounds on both sides of the device alike
        const float gain[2] = { port.channels == 2 ? left : (left + right) / 2, port.channels == 2 ? right : (left + right) / 2 };
        for (size_t i = 0; i < count; ++i)
            samples[i] = static_cast<int16_t>(std::clamp(static_cast<int32_t>(std::lround(samples[i] * gain[i & 1])), -32768, 32767));
    }

    // Grow the device buffer one burst at a time while it underruns.
    AAudioStream *const stream = port.stream;
    if (++port.callbacks_since_tuning >= 64 && stream) {
        port.callbacks_since_tuning = 0;
        const int32_t xruns = AAudioStream_getXRunCount(stream);
        if (xruns > port.last_xruns.load(std::memory_order_relaxed)) {
            port.last_xruns.store(xruns, std::memory_order_relaxed);
            const int32_t size = AAudioStream_getBufferSizeInFrames(stream);
            const int32_t burst = AAudioStream_getFramesPerBurst(stream);
            const int32_t capacity = AAudioStream_getBufferCapacityInFrames(stream);
            if (burst > 0 && size + burst <= capacity)
                AAudioStream_setBufferSizeInFrames(stream, size + burst);
        }
    }

    const int samples_left = static_cast<int>(port.queued_bytes() / static_cast<size_t>(port.frame_bytes));
    if (samples_left < threshold_samples() || got < wanted) {
        // Real-time thread: never wait for a guest thread's state lock; the next pull retries.
        port.notify_output_ready(true);
    }
}

AudioSubmitResult AAudioAdapter::try_audio_output(AudioOutPort &out_port, const void *buffer, bool allow_overflow) {
    auto &port = static_cast<AAudioOutPort &>(out_port);
    if (port.stopping)
        return AudioSubmitResult::stopped;
    if (port.stream_lost.load(std::memory_order_relaxed) && port.stream_lost.exchange(false, std::memory_order_acquire))
        open_stream_later(port.shared_from_this());
    const int samples_available = get_rest_sample(port);
    const int threshold = threshold_samples();
    if (!allow_overflow && samples_available > threshold)
        return AudioSubmitResult::would_block;
    // An overflow submit (the guest's wait expired, e.g. after the device stalled or the app was in the
    // background) adds data on top of a full queue. Without a bound that surplus is never drained and the
    // sound lags further behind the picture every time it happens: drop the stale backlog, one short skip.
    if (samples_available > 4 * threshold) {
        LOG_WARN_ONCE("Audio output backlog of {} samples (limit {}): dropping it to keep audio in sync", samples_available, 4 * threshold);
#ifdef ECV_ORACLE
        ecv::oracle::lab::audio_dropped(samples_available);
#endif
        port.clear_queue();
    }
    const bool put = port.push(buffer, static_cast<size_t>(port.len_bytes));
#ifdef ECV_ORACLE
    if (put && ecv::oracle::lab::audio_armed()) {
        ecv::oracle::lab::audio_submitted(&port, port.len_microseconds, get_rest_sample(port), port.stream_freq);
        ecv::oracle::lab::audio_heard(static_cast<const int16_t *>(buffer), static_cast<size_t>(port.len_bytes) / sizeof(int16_t), port.channels, port.gain_left.load(std::memory_order_relaxed));
    }
#endif
    return put ? AudioSubmitResult::submitted : AudioSubmitResult::error;
}

void AAudioAdapter::set_volume(AudioOutPort &out_port, float master) {
    auto &port = static_cast<AAudioOutPort &>(out_port);
    if (std::isnan(master))
        master = 1.0f;
    const auto gain = [master](const int channel) { return std::max(master, 0.0f) * static_cast<float>(channel) / static_cast<float>(SCE_AUDIO_VOLUME_0DB); };
    port.gain_left.store(gain(port.left_channel_volume), std::memory_order_relaxed);
    port.gain_right.store(gain(port.right_channel_volume), std::memory_order_relaxed);
}

int AAudioAdapter::get_rest_sample(AudioOutPort &out_port) {
    auto &port = static_cast<AAudioOutPort &>(out_port);
    return static_cast<int>(port.queued_bytes() / static_cast<size_t>(port.frame_bytes));
}

void AAudioAdapter::wake_all_ports() {
    for (auto &[_, port_ptr] : state.out_ports) {
        auto &port = static_cast<AAudioOutPort &>(*port_ptr);
        {
            std::lock_guard<std::mutex> lock(port.mutex);
        }
        port.notify_output_ready();
    }
}

bool AAudioAdapter::save_port_state(AudioOutPort &out_port, std::vector<uint8_t> &state) {
    auto &port = static_cast<AAudioOutPort &>(out_port);
    const std::lock_guard lock(port.queue_mutex);
    if (port.ring_size > kMaxSnapshotBytes)
        return false;
    state.clear();
    state.reserve(8 + port.ring_size);
    put_u32(state, kSnapshotMagic);
    put_u32(state, static_cast<uint32_t>(port.ring_size));
    const size_t first = std::min(port.ring_size, port.ring.size() - port.ring_head);
    state.insert(state.end(), port.ring.begin() + static_cast<std::ptrdiff_t>(port.ring_head),
        port.ring.begin() + static_cast<std::ptrdiff_t>(port.ring_head + first));
    state.insert(state.end(), port.ring.begin(), port.ring.begin() + static_cast<std::ptrdiff_t>(port.ring_size - first));
    return true;
}

bool AAudioAdapter::restore_port_state(AudioOutPort &out_port, const std::vector<uint8_t> &state) {
    auto &port = static_cast<AAudioOutPort &>(out_port);
    if (!validate_aaudio_snapshot(state))
        return false;
    uint32_t first = 0;
    get_u32(state, 0, first);
    port.clear_queue();
    if (first != kSnapshotMagic)
        return true; // a save of the previous queue adapter: the few milliseconds queued at save time are not restored
    const size_t bytes = state.size() - 8;
    // Whole frames only, and never more than the queue holds (the newest audio wins).
    size_t usable = std::min(bytes, port.ring.size());
    usable -= usable % static_cast<size_t>(port.frame_bytes);
    return port.push(state.data() + 8 + (bytes - usable), usable);
}
