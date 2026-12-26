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

#include "../state.h"

#include <util/serial_worker.h>

#include <aaudio/AAudio.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

class AAudioAdapter;

// One guest output port: a byte queue of the guest's PCM that the AAudio device callback drains.
struct AAudioOutPort : public AudioOutPort, public std::enable_shared_from_this<AAudioOutPort> {
    AAudioAdapter *adapter = nullptr;
    // Null until the background thread has opened it; the queue takes the guest's audio meanwhile.
    // Guarded by stream_mutex; the device callback reads it without, it runs only while the stream is open.
    AAudioStream *stream = nullptr;
    std::mutex stream_mutex;
    int channels = 2;
    int frame_bytes = 4;
    int stream_freq = 0;

    // Guarded by queue_mutex. The device callback takes only this mutex, never AudioOutPort::mutex.
    std::mutex queue_mutex;
    std::vector<uint8_t> ring;
    size_t ring_head = 0;
    size_t ring_size = 0;

    std::atomic<float> gain_left{ 1.0f }, gain_right{ 1.0f };
    std::atomic<bool> stream_lost{ false };
    std::atomic<int32_t> last_xruns{ 0 };
    int callbacks_since_tuning = 0;

    ~AAudioOutPort() override;

    size_t queued_bytes();
    void clear_queue();
    // Appends bytes; false when they do not fit.
    bool push(const void *data, size_t bytes);
    size_t pop(uint8_t *dst, size_t bytes);
};

// Guest audio straight to AAudio: the same 512-frame pull granularity and queue thresholds the guest pacing was
// tuned for, signed 16-bit PCM at the guest's rate.
class AAudioAdapter : public AudioAdapter {
public:
    explicit AAudioAdapter(AudioState &audio_state);
    ~AAudioAdapter() override;

    bool init() override;
    void switch_state(const bool pause) override;
    AudioOutPortPtr open_port(int nb_channels, int freq, int nb_sample) override;
    AudioOutPortPtr open_port_for_restore(int nb_channels, int freq, int nb_sample) override;
    uint64_t output_wait_timeout_us(const AudioOutPort &port) const override { return port.len_microseconds * 2; }
    AudioSubmitResult try_audio_output(AudioOutPort &out_port, const void *buffer, bool allow_overflow) override;
    void set_volume(AudioOutPort &out_port, float master) override;
    int get_rest_sample(AudioOutPort &out_port) override;
    void wake_all_ports() override;
    bool save_port_state(AudioOutPort &out_port, std::vector<uint8_t> &state) override;
    bool restore_port_state(AudioOutPort &out_port, const std::vector<uint8_t> &state) override;
    // 1 = queue adapter with timed output waits (the wait contract of a save made with the previous queue adapter).
    uint32_t state_codec() const override { return 1; }

    // Device pull of one port; runs on the AAudio real-time thread.
    void on_device_pull(AAudioOutPort &port, void *audio, int32_t frames);

    static constexpr int device_buffer_samples = 512;

private:
    // Has the background thread open the port's stream (closing the one it had) and start it unless paused.
    void open_stream_later(const std::shared_ptr<AAudioOutPort> &port);
    AAudioStream *open_stream(AAudioOutPort &port);
    void request_state(AAudioOutPort &port, bool pause);

    // Opening a stream takes Android up to 200 ms, closing it several; on the console sceAudioOutOpenPort and
    // sceAudioOutReleasePort take 10 us, and games have races that rely on it. Shared with the ports' deleters.
    std::shared_ptr<SerialWorker> stream_worker = std::make_shared<SerialWorker>();
    std::mutex ports_mutex;
    std::vector<std::weak_ptr<AAudioOutPort>> ports;
    // The device starts paused; the first port open (or switch_state(false)) runs it.
    std::atomic<bool> paused{ true };
};

// Validates a queue snapshot of codec 1: the current format, or the one of the previous queue adapter.
bool validate_aaudio_snapshot(const std::vector<uint8_t> &state);
