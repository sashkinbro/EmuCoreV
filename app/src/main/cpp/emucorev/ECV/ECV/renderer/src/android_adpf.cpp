// Ported from EmuCoreX runtime/android_adpf.cpp and EmuCoreD core-common/android_adpf.cpp (same
// author). Resolved with dlsym so the app keeps its minSdk and degrades to a no-op on older
// systems (the NDK API exists from API 33; setThreads from 34, power efficiency from 35).
#include <renderer/android_adpf.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#if defined(__ANDROID__)
#include <android/log.h>
#include <dirent.h>
#include <dlfcn.h>
#include <pthread.h>
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace renderer::adpf {
namespace {
#if defined(__ANDROID__)
constexpr const char *kTag = "EmuCoreVAdpf";
struct APerformanceHintManager;
struct APerformanceHintSession;
struct AWorkDuration;
using FnGetManager = APerformanceHintManager *(*)();
using FnCreateSession = APerformanceHintSession *(*)(APerformanceHintManager *, const int32_t *, size_t, int64_t);
using FnUpdateTarget = int (*)(APerformanceHintSession *, int64_t);
using FnReportActual = int (*)(APerformanceHintSession *, int64_t);
using FnCloseSession = void (*)(APerformanceHintSession *);
using FnSetThreads = int (*)(APerformanceHintSession *, const int32_t *, size_t);
using FnSetPreferPowerEfficiency = int (*)(APerformanceHintSession *, bool);
using FnReportActual2 = int (*)(APerformanceHintSession *, AWorkDuration *);
using FnCreateWorkDuration = AWorkDuration *(*)();
using FnSetWorkDuration = void (*)(AWorkDuration *, int64_t);

struct Api {
    bool attempted = false;
    bool available = false;
    FnGetManager get_manager = nullptr;
    FnCreateSession create_session = nullptr;
    FnUpdateTarget update_target = nullptr;
    FnReportActual report_actual = nullptr;
    FnCloseSession close_session = nullptr;
    FnSetThreads set_threads = nullptr; // API 34
    FnSetPreferPowerEfficiency set_prefer_power_efficiency = nullptr; // API 35
    // API 35: the time of the processors and of the GPU apart
    FnReportActual2 report_actual2 = nullptr;
    FnSetWorkDuration set_start = nullptr, set_total = nullptr, set_cpu = nullptr, set_gpu = nullptr;
    AWorkDuration *work = nullptr; // one for the whole process
    APerformanceHintManager *manager = nullptr;
};

// Only the render thread touches these (one render loop per process).
Api s_api;
APerformanceHintSession *s_session = nullptr;

bool EnsureLoaded() {
    if (s_api.attempted)
        return s_api.available;
    s_api.attempted = true;
    void *library = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
    if (!library)
        return false;
    s_api.get_manager = reinterpret_cast<FnGetManager>(dlsym(library, "APerformanceHint_getManager"));
    s_api.create_session = reinterpret_cast<FnCreateSession>(dlsym(library, "APerformanceHint_createSession"));
    s_api.update_target = reinterpret_cast<FnUpdateTarget>(dlsym(library, "APerformanceHint_updateTargetWorkDuration"));
    s_api.report_actual = reinterpret_cast<FnReportActual>(dlsym(library, "APerformanceHint_reportActualWorkDuration"));
    s_api.close_session = reinterpret_cast<FnCloseSession>(dlsym(library, "APerformanceHint_closeSession"));
    s_api.set_threads = reinterpret_cast<FnSetThreads>(dlsym(library, "APerformanceHint_setThreads"));
    s_api.set_prefer_power_efficiency = reinterpret_cast<FnSetPreferPowerEfficiency>(
        dlsym(library, "APerformanceHint_setPreferPowerEfficiency"));
    const auto create_work = reinterpret_cast<FnCreateWorkDuration>(dlsym(library, "AWorkDuration_create"));
    s_api.report_actual2 = reinterpret_cast<FnReportActual2>(dlsym(library, "APerformanceHint_reportActualWorkDuration2"));
    s_api.set_start = reinterpret_cast<FnSetWorkDuration>(dlsym(library, "AWorkDuration_setWorkPeriodStartTimestampNanos"));
    s_api.set_total = reinterpret_cast<FnSetWorkDuration>(dlsym(library, "AWorkDuration_setActualTotalDurationNanos"));
    s_api.set_cpu = reinterpret_cast<FnSetWorkDuration>(dlsym(library, "AWorkDuration_setActualCpuDurationNanos"));
    s_api.set_gpu = reinterpret_cast<FnSetWorkDuration>(dlsym(library, "AWorkDuration_setActualGpuDurationNanos"));
    if (create_work && s_api.report_actual2 && s_api.set_start && s_api.set_total && s_api.set_cpu && s_api.set_gpu)
        s_api.work = create_work();
    if (!s_api.get_manager || !s_api.create_session || !s_api.update_target || !s_api.report_actual
        || !s_api.close_session) {
        __android_log_print(ANDROID_LOG_INFO, kTag, "APerformanceHint unavailable on this system");
        return false;
    }
    s_api.manager = s_api.get_manager();
    s_api.available = s_api.manager != nullptr;
    if (!s_api.available)
        __android_log_print(ANDROID_LOG_INFO, kTag, "APerformanceHint manager unavailable");
    return s_api.available;
}

void CloseSession() {
    if (s_session && s_api.close_session) {
        s_api.close_session(s_session);
        __android_log_print(ANDROID_LOG_INFO, kTag, "hint session closed");
    }
    s_session = nullptr;
}

bool CreateSession(const std::vector<int32_t> &threads, int64_t target_ns) {
    CloseSession();
    s_session = s_api.create_session(s_api.manager, threads.data(), threads.size(), target_ns);
    if (!s_session) {
        __android_log_print(ANDROID_LOG_WARN, kTag, "hint session refused (%zu threads)", threads.size());
        return false;
    }
    if (s_api.set_prefer_power_efficiency)
        s_api.set_prefer_power_efficiency(s_session, false);
    __android_log_print(ANDROID_LOG_INFO, kTag, "hint session created: %zu threads, target %.2f ms",
        threads.size(), static_cast<double>(target_ns) / 1e6);
    return true;
}

/** The frame that ended at [now_ns]. */
void Report(int64_t now_ns, int64_t interval_ns, int64_t gpu_busy_ns) {
    const int64_t actual = std::clamp(interval_ns, kMinActualNs, kMaxActualNs);
    if (s_api.work && gpu_busy_ns > 0) {
        s_api.set_start(s_api.work, now_ns - interval_ns);
        s_api.set_total(s_api.work, actual);
        s_api.set_cpu(s_api.work, actual);
        s_api.set_gpu(s_api.work, std::min(gpu_busy_ns, actual));
        if (s_api.report_actual2(s_session, s_api.work) == 0)
            return;
        s_api.work = nullptr; // refused: the plain way from now on
        __android_log_print(ANDROID_LOG_INFO, kTag, "GPU times refused");
    }
    s_api.report_actual(s_session, actual);
}

/** utime + stime of every thread of this process, in clock ticks. */
BusyThreadScan::Ticks ReadThreadTicks() {
    BusyThreadScan::Ticks result;
    DIR *dir = opendir("/proc/self/task");
    if (!dir)
        return result;
    while (const dirent *entry = readdir(dir)) {
        const int32_t tid = static_cast<int32_t>(std::strtol(entry->d_name, nullptr, 10));
        if (tid <= 0)
            continue;
        char path[64];
        std::snprintf(path, sizeof(path), "/proc/self/task/%d/stat", tid);
        FILE *file = std::fopen(path, "re");
        if (!file)
            continue;
        char buffer[512];
        const size_t read = std::fread(buffer, 1, sizeof(buffer) - 1, file);
        std::fclose(file);
        buffer[read] = '\0';
        // The thread name may hold spaces or parentheses: fields restart after the last ')'.
        const char *cursor = std::strrchr(buffer, ')');
        if (!cursor)
            continue;
        ++cursor;
        // After ')': state is field 3; utime and stime are fields 14 and 15.
        uint64_t utime = 0, stime = 0;
        for (int field = 3; field <= 15 && *cursor; ++field) {
            while (*cursor == ' ')
                ++cursor;
            char *end = nullptr;
            if (field == 14)
                utime = std::strtoull(cursor, &end, 10);
            else if (field == 15)
                stime = std::strtoull(cursor, &end, 10);
            while (*cursor && *cursor != ' ')
                ++cursor;
        }
        result.emplace_back(tid, utime + stime);
    }
    closedir(dir);
    return result;
}

void SetUpScanThread() {
    pthread_setname_np(pthread_self(), "ecv-adpf-scan");
    setpriority(PRIO_PROCESS, static_cast<id_t>(gettid()), 10);
}

// A guest thread joins when it kept a core at least 10% busy over the scan window.
uint64_t MinBusyTicks() {
    const long ticks_per_second = sysconf(_SC_CLK_TCK);
    return static_cast<uint64_t>(
        std::max(1L, ticks_per_second > 0 ? ticks_per_second : 100) * (kThreadScanIntervalNs / 1'000'000'000) / 10);
}
#endif
} // namespace

#if defined(__ANDROID__)
RenderLoopHint::RenderLoopHint()
    : scan_(ReadThreadTicks, SetUpScanThread) {}
#else
RenderLoopHint::RenderLoopHint()
    : scan_([] { return BusyThreadScan::Ticks{}; }) {}
#endif

int64_t MonotonicNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void RenderLoopHint::Frame(int64_t now_ns, int64_t target_ns, int64_t gpu_busy_ns) {
    const int64_t interval = tracker_.Sample(now_ns);
#if defined(__ANDROID__)
    if (now_ns < retry_after_ns_)
        return;
    const int64_t target = std::clamp(target_ns, kMinTargetNs, kMaxTargetNs);
    if (!active_) {
        if (!EnsureLoaded()) {
            // Never available on this system: stop asking for the rest of the process.
            retry_after_ns_ = INT64_MAX;
            return;
        }
        render_tid_ = static_cast<int32_t>(gettid());
        threads_ = { render_tid_ };
        if (!CreateSession(threads_, target)) {
            retry_after_ns_ = now_ns + kRetryBackoffNs;
            threads_.clear();
            return;
        }
        active_ = true;
        target_ns_ = target;
        scan_.Request(render_tid_, kMaxGuestThreads, MinBusyTicks());
        next_scan_ns_ = now_ns + kThreadScanIntervalNs;
    }
    if (target != target_ns_ && s_api.update_target(s_session, target) == 0)
        target_ns_ = target;

    if (now_ns >= next_scan_ns_) {
        scan_.Request(render_tid_, kMaxGuestThreads, MinBusyTicks());
        next_scan_ns_ = now_ns + kThreadScanIntervalNs;
    }
    if (auto busiest = scan_.Take()) {
        busiest->push_back(render_tid_);
        auto next = NormalizeThreads(std::move(*busiest));
        if (next != threads_) {
            if (s_api.set_threads && s_api.set_threads(s_session, next.data(), next.size()) == 0) {
                threads_ = std::move(next);
                __android_log_print(ANDROID_LOG_INFO, kTag, "hint session threads updated (%zu)", threads_.size());
            } else if (CreateSession(next, target_ns_)) {
                threads_ = std::move(next);
            } else {
                active_ = false;
                threads_.clear();
                scan_.Cancel();
                retry_after_ns_ = now_ns + kRetryBackoffNs;
                return;
            }
        }
    }
    if (interval > 0)
        Report(now_ns, interval, gpu_busy_ns);
#else
    (void)interval;
    (void)target_ns;
    (void)gpu_busy_ns;
#endif
}

void RenderLoopHint::Pause() {
    tracker_.Reset();
    if (!active_)
        return;
    active_ = false;
    threads_.clear();
    scan_.Cancel();
    target_ns_ = 0;
#if defined(__ANDROID__)
    CloseSession();
#endif
}

} // namespace renderer::adpf
