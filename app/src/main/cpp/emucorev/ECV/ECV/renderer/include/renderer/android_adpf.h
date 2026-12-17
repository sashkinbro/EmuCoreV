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
#include <cstddef>
#include <cstdint>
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

/** Target frame time for a display refresh rate and frame limit; the frame limit wins when set. */
inline int64_t TargetFrameNs(int refresh_hz, int frame_limit) {
    const int hz = frame_limit > 0 ? frame_limit : ((refresh_hz > 1 && refresh_hz < 1000) ? refresh_hz : 60);
    return std::clamp<int64_t>(1'000'000'000LL / hz, kMinTargetNs, kMaxTargetNs);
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
 * Hint session driven from the render loop. Not thread-safe: every call must come from the
 * render thread. All calls are no-ops when APerformanceHint is unavailable (it needs Android 13 /
 * API 33; some vendor builds refuse sessions) and never throw.
 */
class RenderLoopHint {
public:
    RenderLoopHint() = default;
    RenderLoopHint(const RenderLoopHint &) = delete;
    RenderLoopHint &operator=(const RenderLoopHint &) = delete;
    ~RenderLoopHint() { Pause(); }

    /** Call once per guest frame boundary. Opens or updates the session and reports the interval. */
    void Frame(int64_t now_ns, int64_t target_ns);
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
    std::vector<std::pair<int32_t, uint64_t>> last_ticks_;
};

} // namespace renderer::adpf
