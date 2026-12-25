// Vita3K emulator project
// SPDX-License-Identifier: GPL-2.0-or-later
#include <audio/continuation.h>
#include <audio/state.h>
#include <kernel/state.h>
#include <kernel/thread/thread_state.h>
#include <mem/ptr.h>
#include <util/log.h>

#include <cerrno>
#ifdef ECV_ORACLE
#include <ecv_lab.h> // oracle: lab A/B switches (debug builds only)
#endif
#ifdef __ANDROID__
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace {
// The guest thread that feeds sceAudioOutOutput takes the host stream lock for every grain, and the real-time audio device
// thread (THREAD_PRIORITY_AUDIO) takes the same lock for every device pull. A default-priority producer that is preempted
// while it holds the lock keeps the device thread waiting for the whole scheduler latency of a loaded CPU, which the
// platform buffer then plays as a gap. Raising the producer to THREAD_PRIORITY_URGENT_DISPLAY (-8) keeps it from being
// preempted by ordinary guest/render threads; it only runs for the short time a grain takes.
void boost_audio_producer_priority() {
#ifdef __ANDROID__
    static thread_local bool done = false;
    if (done)
        return;
    done = true;
#ifdef ECV_ORACLE
    if (ecv::oracle::lab::audio_ab_off(0)) // A/B switch: audio-no-boost
        return;
#endif
    constexpr int kUrgentDisplay = -8;
    if (setpriority(PRIO_PROCESS, static_cast<id_t>(::syscall(SYS_gettid)), kUrgentDisplay) != 0)
        LOG_WARN_ONCE("Could not raise the audio output thread priority (errno {})", errno);
#endif
}

// Measured on the console: a port that was released (or never opened with a number already given out) and a number never given out
constexpr int32_t port_not_opened = static_cast<int32_t>(0x80260001U);
constexpr int32_t port_never_existed = static_cast<int32_t>(0x8026000AU);
uint64_t wall_us() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
AudioOutPortPtr find_port(AudioState &audio, int id) {
    const std::lock_guard lock(audio.mutex);
    const auto found = audio.out_ports.find(id);
    return found == audio.out_ports.end() ? nullptr : found->second;
}
int32_t missing_port(AudioState &audio, int id) {
    const std::lock_guard lock(audio.mutex);
    return id > 0 && id < audio.next_port_id ? port_not_opened : port_never_existed;
}
// The port a thread was outputting to is gone. sceAudioOutSetConfig puts another one in its place under the same number: the
// caller's port still exists, only this buffer is lost.
int32_t port_gone(AudioState &audio, const AudioOutPortPtr &port, int id) {
    const auto now = find_port(audio, id);
    return now && now != port ? 0 : port_not_opened;
}
bool matching_port(const AudioOutPort &port, const std::array<uint32_t, 8> &args) {
    return !port.stopping && args[7] == 1 && args[2] <= 2
        && args[3] == port.len && args[4] == port.len_bytes
        && args[5] == port.freq && args[6] == port.mode;
}
struct OutputSubscription {
    AudioOutPort &port;
    int id;
    OutputSubscription(AudioOutPort &port, const ThreadStatePtr &thread) : port(port), id(thread->id) {
        std::weak_ptr<ThreadState> weak = thread;
        const std::lock_guard lock(port.output_wakers_mutex);
        port.output_wakers[id] = [weak](bool nonblocking) {
            if (const auto thread = weak.lock()) {
                if (nonblocking)
                    thread->try_wake();
                else
                    thread->wake();
            }
        };
    }
    ~OutputSubscription() {
        const std::lock_guard lock(port.output_wakers_mutex);
        port.output_wakers.erase(id);
    }
};
} // namespace

// sceAudioOutOutput without a buffer: back when the last buffer has been played, one grain after it was taken (measured on the
// console). Our queue is longer than the console's, so the time counts, not the queue. A save meanwhile keeps it as phase 1.
static int32_t audio_output_drain(KernelState &kernel, AudioState &audio, ThreadState &thread, const AudioOutPortPtr &port, const int id) {
    const auto self = kernel.get_thread(thread.id);
    if (!self)
        return port_gone(audio, port, id);
    Deadline end;
    {
        const std::lock_guard lock(port->mutex);
        const uint64_t passed = wall_us() - port->last_output;
        end = std::chrono::steady_clock::now() + std::chrono::microseconds(passed < port->len_microseconds ? port->len_microseconds - passed : 0);
    }
    WaitContinuationScope scope(thread, WaitOperation::audio_output,
        { uint32_t(id), 0, 1, uint32_t(port->len), uint32_t(port->len_bytes), uint32_t(port->freq), uint32_t(port->mode), 1 }, nullptr, false, end);
    auto &record = *scope.record;
    {
        const std::lock_guard lock(record.mutex);
        if (!matching_port(*port, record.state.args))
            return port_gone(audio, port, id);
        record.object = port;
        record.state.target = { SCE_KERNEL_WAITTYPE_EVENT, id };
    }
    const OutputSubscription subscription(*port, self); // the port may be released meanwhile
    while (!port->stopping && std::chrono::steady_clock::now() < record.deadline) {
        const auto waited = thread.wait({ SCE_KERNEL_WAITTYPE_EVENT, id }, record.deadline, false);
        if (!waited)
            return guest_result(waited);
    }
    return port->stopping ? port_gone(audio, port, id) : 0;
}

int32_t audio_output_wait(KernelState &kernel, AudioState &audio, MemState &mem,
    ThreadState &thread, int id, Address buffer) {
    const auto port = find_port(audio, id);
    if (!port || !audio.adapter)
        return missing_port(audio, id);
    if (!buffer)
        return audio_output_drain(kernel, audio, thread, port, id);
    boost_audio_producer_priority();
    const auto self = kernel.get_thread(thread.id);
    if (!self)
        return port_gone(audio, port, id);
    const uint64_t capacity_timeout = audio.adapter->output_wait_timeout_us(*port);
    const auto initial_deadline = capacity_timeout ? std::chrono::steady_clock::now()
        + std::chrono::microseconds(capacity_timeout) : Deadline::max();
    WaitContinuationScope scope(thread, WaitOperation::audio_output,
        {uint32_t(id), buffer, 0, uint32_t(port->len), uint32_t(port->len_bytes),
            uint32_t(port->freq), uint32_t(port->mode), 1}, nullptr, false, initial_deadline);
    auto &record = *scope.record;
    uint32_t phase;
    {
        const std::lock_guard lock(record.mutex);
        if (!matching_port(*port, record.state.args))
            return port_gone(audio, port, id);
        record.object = port;
        record.state.target = {SCE_KERNEL_WAITTYPE_EVENT, id};
        phase = record.state.args[2];
    }
    // Install before checking capacity. A callback between the check and wait
    // leaves a sticky kernel wake, rather than a lost condition-variable signal.
    OutputSubscription subscription(*port, self);
    while (phase == 0) {
        AudioSubmitResult result;
        {
            const std::lock_guard producer_lock(port->mutex);
            const bool expired = record.deadline != Deadline::max()
                && std::chrono::steady_clock::now() >= record.deadline;
            result = audio.adapter->try_audio_output(*port, Ptr<const void>(buffer).get(mem), expired);
            if (result == AudioSubmitResult::submitted) {
                const uint64_t now = wall_us();
                const uint64_t diff = now >= port->last_output ? now - port->last_output : 0;
                const uint64_t pacing = diff < port->len_microseconds
                    && port->len_microseconds - diff > 1000 ? (port->len_microseconds - diff) / 2 : 0;
                // Submission and phase commit cannot be captured separately:
                // the guest thread is still running, and the producer is locked.
                const std::lock_guard lock(record.mutex);
                phase = record.state.args[2] = pacing ? 1 : 2;
                record.deadline = pacing ? std::chrono::steady_clock::now()
                    + std::chrono::microseconds(pacing) : std::chrono::steady_clock::now();
                record.state.infinite = false;
                if (!pacing)
                    port->last_output = now;
            }
        }
        if (result == AudioSubmitResult::stopped || result == AudioSubmitResult::error)
            return port_gone(audio, port, id);
        if (result == AudioSubmitResult::would_block) {
            const auto waited = thread.wait({SCE_KERNEL_WAITTYPE_EVENT, id}, record.deadline, false);
            if (!waited)
                return guest_result(waited);
        }
    }
    while (phase == 1) {
        if (port->stopping)
            return port_gone(audio, port, id);
        if (std::chrono::steady_clock::now() >= record.deadline)
            break;
        const auto waited = thread.wait({SCE_KERNEL_WAITTYPE_EVENT, id}, record.deadline, false);
        if (!waited)
            return guest_result(waited);
    }
    if (phase == 1) {
        const std::lock_guard lock(port->mutex);
        port->last_output = wall_us();
    }
    return port->len;
}

void register_audio_wait_handlers(KernelState &kernel, AudioState &audio, MemState &mem) {
    kernel.wait_resume_handlers[WaitOperation::audio_output] = {
        [&audio](ThreadState &, const std::shared_ptr<WaitContinuation> &record) {
            std::array<uint32_t, 8> args;
            {
                const std::lock_guard lock(record->mutex);
                args = record->state.args;
            }
            const auto port = find_port(audio, int(args[0]));
            if (!port || !matching_port(*port, args))
                return false;
            const std::lock_guard lock(record->mutex);
            record->object = port;
            return true;
        },
        [&kernel, &audio, &mem](ThreadState &thread, const std::shared_ptr<WaitContinuation> &record) {
            return audio_output_wait(kernel, audio, mem, thread,
                int(record->state.args[0]), record->state.args[1]);
        }
    };
}

bool validate_audio_wait_configuration(const WaitContinuationSnapshot &wait,
    const AudioWaitConfiguration &port, const std::function<bool(Address, size_t)> &contains,
    std::string &error) {
    const auto &a = wait.args;
    const auto fail = [&] { error = "audio output continuation disagrees with saved playback port"; return false; };
    if (wait.operation != WaitOperation::audio_output || port.id <= 0 || port.len <= 0
        || port.len_bytes <= 0 || port.freq <= 0 || port.mode < 0 || port.mode > 1
        || (port.codec != 1 && port.codec != 2) || a[7] != 1 || a[2] > 2
        || a[0] != uint32_t(port.id) || a[3] != uint32_t(port.len)
        || a[4] != uint32_t(port.len_bytes) || a[5] != uint32_t(port.freq)
        || a[6] != uint32_t(port.mode) || (a[1] == 0 && a[2] != 1) || wait.timeout_address
        || wait.callbacks || wait.queued || wait.has_result || wait.sequence
        || wait.target.type != SCE_KERNEL_WAITTYPE_EVENT || wait.target.id != port.id)
        return fail();
    if (a[2] == 0) {
        if (!contains(a[1], a[4]))
            return fail();
        if (port.codec == 2 ? !wait.infinite
                            : wait.infinite || wait.remaining_us > port.len_microseconds * 2)
            return fail();
    } else if (wait.infinite || wait.remaining_us > (a[2] != 1 ? 0 : a[1] == 0 ? port.len_microseconds : port.len_microseconds / 2)) {
        return fail();
    }
    return true;
}
