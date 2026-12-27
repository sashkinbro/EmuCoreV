// Android Dynamic Performance Framework (APerformanceHint) session for the render loop.
// Ported from EmuCoreX's runtime/android_adpf.cpp and EmuCoreD's core-common/android_adpf
// (same author), adapted to the Vita core.
//
// Without input, Android's touch boost ends and some governors (MediaTek in particular) lower
// CPU clocks until the emulator misses its frame budget. A hint session tells the scheduler
// which threads run the emulated frame and how long each frame took against its target, so
// clocks follow the actual workload. On the Vita core the frame is produced by the render
// thread plus a few busy guest threads (the game's main and GXM threads), so the session holds
// the render thread and the busiest other threads of the process.
#pragma once

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace renderer::adpf {

constexpr int64_t kMinTargetNs = 4'000'000; // 250 Hz
constexpr int64_t kMaxTargetNs = 50'000'000; // 20 Hz
constexpr int64_t kMinActualNs = 1'000'000; // 1 ms
constexpr int64_t kMaxActualNs = 100'000'000; // 100 ms
// A gap this long is a pause, surface loss or boot stall, not a frame.
constexpr int64_t kMaxFrameGapNs = 1'000'000'000;
// Guest threads besides the render thread kept in the session.
constexpr size_t kMaxGuestThreads = 4;
// How often the busiest guest threads are chosen again.
constexpr int64_t kThreadScanIntervalNs = 5'000'000'000;
// A refused session is asked for again only after this long, never in a tight loop.
constexpr int64_t kRetryBackoffNs = 30'000'000'000;

/**
 * Target frame time for a display refresh rate and frame limit; the frame limit wins when set.
 * [vblanks_per_flip] is what the game waits for around each flip: a 30 fps title that is on time
 * must not be reported as late, that keeps the clocks at maximum until the device throttles.
 */
inline int64_t TargetFrameNs(int refresh_hz, int frame_limit, int vblanks_per_flip = 1) {
    const int display_hz = (refresh_hz > 1 && refresh_hz < 1000) ? refresh_hz : 60;
    const int hz = frame_limit > 0 ? frame_limit : display_hz;
    int64_t target = 1'000'000'000LL / hz;
    if (vblanks_per_flip > 1)
        target = std::max<int64_t>(target, 1'000'000'000LL * vblanks_per_flip / display_hz);
    return std::clamp<int64_t>(target, kMinTargetNs, kMaxTargetNs);
}

/** Positive, sorted and unique thread ids. */
inline std::vector<int32_t> NormalizeThreads(std::vector<int32_t> tids) {
    tids.erase(std::remove_if(tids.begin(), tids.end(), [](int32_t tid) { return tid <= 0; }), tids.end());
    std::sort(tids.begin(), tids.end());
    tids.erase(std::unique(tids.begin(), tids.end()), tids.end());
    return tids;
}

/**
 * The [limit] threads with the most CPU time since the previous scan, from (tid, cpu ticks)
 * pairs of this scan and the previous one. Threads that used less than [min_ticks] are left out,
 * and so is [exclude] (the render thread, which is always in the session).
 */
inline std::vector<int32_t> BusiestThreads(const std::vector<std::pair<int32_t, uint64_t>> &now,
    const std::vector<std::pair<int32_t, uint64_t>> &before, int32_t exclude, size_t limit, uint64_t min_ticks) {
    std::vector<std::pair<uint64_t, int32_t>> deltas;
    for (const auto &[tid, ticks] : now) {
        if (tid == exclude)
            continue;
        const auto it = std::find_if(before.begin(), before.end(), [tid = tid](const auto &entry) { return entry.first == tid; });
        if (it == before.end() || ticks < it->second)
            continue;
        const uint64_t delta = ticks - it->second;
        if (delta >= min_ticks)
            deltas.emplace_back(delta, tid);
    }
    std::sort(deltas.begin(), deltas.end(), [](const auto &a, const auto &b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    });
    std::vector<int32_t> result;
    for (size_t i = 0; i < deltas.size() && i < limit; ++i)
        result.push_back(deltas[i].second);
    return result;
}

/**
 * Finds the busiest threads on a thread of its own: reading /proc for every thread of the process
 * takes milliseconds, too long for the render thread. Each request compares the CPU ticks with
 * those of the request before it; the first one after construction or Cancel() only stores them.
 * The worker starts with the first request and sleeps between requests.
 */
class BusyThreadScan {
public:
    using Ticks = std::vector<std::pair<int32_t, uint64_t>>;

    /** [read] returns (tid, cpu ticks) pairs, [setup] runs first; both are called on the worker. */
    explicit BusyThreadScan(std::function<Ticks()> read, std::function<void()> setup = {})
        : read_(std::move(read))
        , setup_(std::move(setup)) {}
    BusyThreadScan(const BusyThreadScan &) = delete;
    BusyThreadScan &operator=(const BusyThreadScan &) = delete;
    ~BusyThreadScan() {
        {
            const std::lock_guard lock(mutex_);
            stop_ = true;
        }
        wake_.notify_all();
        if (worker_.joinable())
            worker_.join();
    }

    /** Arguments as for BusiestThreads(). Never waits for the scan. */
    void Request(int32_t exclude, size_t limit, uint64_t min_ticks) {
        if (!worker_.joinable()) {
            try {
                worker_ = std::thread([this] { Run(); });
            } catch (const std::system_error &) {
                return; // no scan this time, the session keeps its threads
            }
        }
        {
            const std::lock_guard lock(mutex_);
            exclude_ = exclude;
            limit_ = limit;
            min_ticks_ = min_ticks;
            requested_ = true;
        }
        wake_.notify_all();
    }

    /** The threads found since the last call, if a scan has finished. Cheap enough for every frame. */
    std::optional<std::vector<int32_t>> Take() {
        if (!ready_.load(std::memory_order_acquire))
            return std::nullopt;
        const std::lock_guard lock(mutex_);
        ready_.store(false, std::memory_order_relaxed);
        return std::exchange(result_, std::nullopt);
    }

    /** Forgets the stored ticks and any result, also that of a scan still running. */
    void Cancel() {
        const std::lock_guard lock(mutex_);
        ++generation_;
        requested_ = false;
        previous_.reset();
        result_.reset();
        ready_.store(false, std::memory_order_relaxed);
    }

private:
    void Run() {
        if (setup_)
            setup_();
        std::unique_lock lock(mutex_);
        while (true) {
            wake_.wait(lock, [this] { return stop_ || requested_; });
            if (stop_)
                return;
            requested_ = false;
            const uint64_t generation = generation_;
            lock.unlock();
            Ticks now;
            try {
                now = read_();
            } catch (const std::exception &) {
                now.clear();
            }
            lock.lock();
            if (generation != generation_)
                continue;
            if (previous_) {
                result_ = BusiestThreads(now, *previous_, exclude_, limit_, min_ticks_);
                ready_.store(true, std::memory_order_release);
            }
            previous_ = std::move(now);
        }
    }

    const std::function<Ticks()> read_;
    const std::function<void()> setup_;
    std::thread worker_; // owner's thread only
    std::mutex mutex_; // guards everything below; never held while reading /proc
    std::condition_variable wake_;
    bool stop_ = false;
    bool requested_ = false;
    uint64_t generation_ = 0;
    int32_t exclude_ = 0;
    size_t limit_ = 0;
    uint64_t min_ticks_ = 0;
    std::optional<Ticks> previous_;
    std::optional<std::vector<int32_t>> result_;
    std::atomic<bool> ready_{ false }; // result_ is set
};

/**
 * Wall-clock time between consecutive frame boundaries. Includes the throttle wait, like
 * EmuCoreX: a frame that keeps up reports its target, a late frame reports more, and the
 * scheduler raises clocks before the guest slows down.
 */
class FrameIntervalTracker {
public:
    /** Returns the interval that just ended, or 0 when there is no valid sample. */
    int64_t Sample(int64_t now_ns) {
        const int64_t previous = last_ns_;
        last_ns_ = now_ns;
        if (previous <= 0 || now_ns <= previous)
            return 0;
        const int64_t interval = now_ns - previous;
        return interval > kMaxFrameGapNs ? 0 : interval;
    }
    void Reset() { last_ns_ = 0; }

private:
    int64_t last_ns_ = 0;
};

/** CLOCK_MONOTONIC nanoseconds. */
int64_t MonotonicNs();

/**
 * How long the GPU worked, from what the thread that waits for it sees: work starts when it is handed over or when the work before
 * it ends, whichever is later. Without this the system only sees frames that are on time and leaves the GPU at its lowest clock,
 * so the first frames of a heavier scene come late while the clock goes up.
 */
class GpuBusyTime {
public:
    /** Waiting thread: work handed over at [submitted_ns] is done at [done_ns]. */
    void Done(int64_t submitted_ns, int64_t done_ns) {
        const int64_t start = std::max(submitted_ns, last_done_ns_);
        if (done_ns > start)
            busy_ns_.fetch_add(done_ns - start, std::memory_order_relaxed);
        last_done_ns_ = std::max(last_done_ns_, done_ns);
    }
    /** Waiting thread: until [released_ns] everything not done yet stood behind a picture the display had not given back. The GPU did nothing. */
    void DisplayReleased(int64_t released_ns) { last_done_ns_ = std::max(last_done_ns_, released_ns); }
    /** One thread: the time since the last call. */
    int64_t Take() {
        const int64_t total = Total();
        return total - std::exchange(taken_ns_, total);
    }
    /** Any thread: the time since the start. */
    int64_t Total() const { return busy_ns_.load(std::memory_order_relaxed); }

private:
    int64_t last_done_ns_ = 0; // waiting thread only
    int64_t taken_ns_ = 0; // of the thread that calls Take
    std::atomic<int64_t> busy_ns_{ 0 };
};

/**
 * Hint session driven from the render loop. Not thread-safe: every call must come from the
 * render thread. All calls are no-ops when APerformanceHint is unavailable (it needs Android 13 /
 * API 33; some vendor builds refuse sessions) and never throw.
 */
class RenderLoopHint {
public:
    RenderLoopHint();
    RenderLoopHint(const RenderLoopHint &) = delete;
    RenderLoopHint &operator=(const RenderLoopHint &) = delete;
    ~RenderLoopHint() { Pause(); }

    /** Call once per guest frame boundary. Opens or updates the session, reports the interval and the time the GPU worked in it. */
    void Frame(int64_t now_ns, int64_t target_ns, int64_t gpu_busy_ns = 0);
    /** Closes the session while the guest is paused, in the background or stopping. */
    void Pause();

private:
    FrameIntervalTracker tracker_;
    bool active_ = false;
    int32_t render_tid_ = 0;
    int64_t target_ns_ = 0;
    int64_t next_scan_ns_ = 0;
    int64_t retry_after_ns_ = 0;
    std::vector<int32_t> threads_;
    BusyThreadScan scan_;
};

} // namespace renderer::adpf
