// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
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

#if defined(__linux__)
#include <sys/prctl.h>
#endif

#include <condition_variable>
#include <system_error>
#include <thread>

#ifdef TRACY_ENABLE
#include <tracy/Tracy.hpp>
#endif

#include <cpu/common.h>
#include <kernel/state.h>
#include <kernel/sync_primitives.h>
#include <mem/functions.h>

#include <kernel/thread/thread_state.h>

#include <cpu/functions.h>
#include <cpu/translate_ahead.h>
#include <mem/ptr.h>
#include <util/lock_and_find.h>
#include <util/host_timer.h>
#include <util/log.h>
#if ECV_ORACLE && defined(__ANDROID__)
#include <android/log.h>
#include <util/lab_native_stacks.h>
#endif


#include <algorithm>
#include <chrono>
#include <fstream>
#include <iomanip>

int CorenumAllocator::new_corenum() {
    const std::lock_guard<std::mutex> guard(lock);

    uint32_t size = 1;
    return alloc.allocate_from(0, size);
}

void CorenumAllocator::free_corenum(const int num) {
    const std::lock_guard<std::mutex> guard(lock);
    alloc.free(num, 1);
}

void CorenumAllocator::set_max_core_count(const std::size_t max) {
    const std::lock_guard<std::mutex> guard(lock);
    alloc.set_maximum(max);
}

void set_current_thread_state(SceUID id, const ThreadStatePtr &thread);
void clear_current_thread_state();

// The creator keeps the parameters on its stack until the worker has copied them.
struct ThreadStartHandshake {
    std::mutex mutex;
    std::condition_variable changed;
    bool copied = false;

    void signal() {
        {
            const std::lock_guard<std::mutex> guard(mutex);
            copied = true;
        }
        changed.notify_all();
    }

    void wait() {
        std::unique_lock<std::mutex> guard(mutex);
        changed.wait(guard, [this] { return copied; });
    }
};

struct ThreadParams {
    KernelState *kernel = nullptr;
    SceUID thid = SCE_KERNEL_ERROR_ILLEGAL_THREAD_ID;
    HostThreadRegistry::Token host_token = 0;
    std::shared_ptr<ThreadStartHandshake> started;
};

static void set_host_thread_name(const std::string &name) {
#if defined(__linux__)
    // The kernel keeps 15 characters.
    prctl(PR_SET_NAME, name.substr(0, 15).c_str(), 0, 0, 0);
#endif
}

static void thread_function(const ThreadParams *data) {
    assert(data != nullptr);
    const ThreadParams params = *data;
    params.started->signal();
    ThreadStatePtr thread = params.kernel->get_thread(params.thid);
    set_current_thread_state(params.thid, thread);
    precise_timers_for_this_thread();
#ifdef TRACY_ENABLE
    if (!thread->name.empty()) {
        tracy::SetThreadName(thread->name.c_str());
    } else {
        std::string th_name = "TID:" + std::to_string(thread->id);
        tracy::SetThreadName(th_name.c_str());
    }
#endif

    thread->run_loop();
    const uint32_t r0 = read_reg(*thread->cpu, 0);
    const SceUID id = thread->id;
    const int processor_id = get_processor_id(*thread->cpu);
    // Drop known host-local owners before publishing guest completion. The
    // retained host handle also covers any other C++ TLS destructors.
    thread->clear_wait_continuations();
    thread.reset();
    clear_current_thread_state();
    clear_sync_primitive_thread_cache();
    params.kernel->host_threads.finished(params.host_token);

    {
        std::lock_guard<std::mutex> lock(params.kernel->mutex);
        params.kernel->threads.erase(id);
        params.kernel->corenum_allocator.free_corenum(processor_id);
        params.kernel->thread_deleted_cond.notify_all();
    }

    static_cast<void>(r0);
}

static std::atomic<uint64_t> next_sync_cache_identity{ 1 };

KernelState::KernelState()
    : sync_cache_identity(next_sync_cache_identity.fetch_add(1, std::memory_order_relaxed))
    , debugger(*this) {
}

bool KernelState::init(MemState &mem, const CallImportFunc &call_import, bool cpu_opt) {
    corenum_allocator.set_max_core_count(MAX_CORE_COUNT);

    process_clock_pause.reset(rtc_get_ticks(rtc_base_ticks()));
    base_tick = { rtc_base_ticks() };
    this->call_import = call_import;
    this->cpu_opt = cpu_opt;

    // Generate halt instruction (NOP + WFI)
    halt_instruction = alloc_block(mem, 4, "halt_instruction");
    const auto halt_ptr = halt_instruction.get_ptr<uint16_t>().get(mem);
    halt_ptr[0] = 0xBF00; // NOP
    halt_ptr[1] = 0xBF30; // WFI
    halt_instruction_pc = halt_instruction.get() | 1; // thumb mode pc

    return true;
}

void KernelState::load_process_param(MemState &mem, Ptr<uint32_t> ptr) {
    const SceProcessParam *param = ptr.cast<SceProcessParam>().get(mem);
    if (param->version == 0) {
        // Homebrews built with old vitasdk
        process_param = nullptr;
        return;
    }
    process_param = ptr.cast<SceProcessParam>();
#if ECV_ORACLE && defined(__ANDROID__)
    __android_log_print(ANDROID_LOG_INFO, "ECVLAB", "the program says SDK %08x", param->fw_version);
#endif
    // VAR_NID(__sce_libcparam, 0xDF084DFA)
    // no memory leak because we don't allocate memory for this variable intially
    export_nids[0xDF084DFA] = process_param.get(mem)->sce_libc_param.address();
}

void KernelState::set_memory_watch(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex);
    for (const auto &thread : threads) {
        auto &cpu = *thread.second->cpu;
        if (enabled != get_log_mem(cpu)) {
            if (enabled)
                set_log_mem(cpu, true);
            else
                set_log_mem(cpu, false);
        }
    }
}

void KernelState::invalidate_jit_cache(Address start, size_t length) {
    std::lock_guard<std::mutex> lock(mutex);
    const void *done = nullptr;
    for (const auto &[_, thread] : threads) {
        const void *const code = shared_code(*thread->cpu);
        if (code && code == done)
            continue;
        ::invalidate_jit_cache(*thread->cpu, start, length);
        done = code ? code : done;
    }
}

static thread_local SceUID tls_self_id = 0;
static thread_local ThreadStatePtr tls_self;

void set_current_thread_state(SceUID id, const ThreadStatePtr &thread) {
    tls_self_id = id;
    tls_self = thread;
}

void clear_current_thread_state() {
    tls_self_id = 0;
    tls_self.reset();
}

ThreadStatePtr KernelState::get_thread(SceUID thread_id) {
    if (thread_id == tls_self_id && tls_self)
        return tls_self;
    return lock_and_find(thread_id, threads, mutex);
}

SceUID KernelState::create_callback(const ThreadStatePtr &thread, const char *name, Ptr<SceKernelCallbackFunction> func, Ptr<void> common) {
    const std::lock_guard<std::mutex> lock(mutex);
    const SceUID uid = get_next_uid();
    const CallbackPtr cb = std::make_shared<Callback>(uid, thread, name, func, common);
    callbacks.emplace(uid, cb);
    thread->add_callback(cb);
    return uid;
}

bool KernelState::delete_callback(SceUID id) {
    const std::lock_guard<std::mutex> lock(mutex);
    const auto it = callbacks.find(id);
    if (it == callbacks.end())
        return false;
    it->second->mark_deleted();
    callbacks.erase(it);
    return true;
}

ThreadStatePtr KernelState::create_thread(MemState &mem, const char *name, Ptr<const void> entry_point) {
    return create_thread(mem, name, entry_point, SCE_KERNEL_DEFAULT_PRIORITY, SCE_KERNEL_THREAD_CPU_AFFINITY_MASK_DEFAULT, SCE_KERNEL_STACK_SIZE_USER_MAIN, nullptr);
}

ThreadStatePtr KernelState::create_thread(MemState &mem, const char *name, Ptr<const void> entry_point, int init_priority, SceInt32 affinity_mask, int stack_size, const SceKernelThreadOptParam *option, const bool apart) {
    if (!begin_thread_creation())
        return nullptr;
    struct CreationGuard {
        KernelState &kernel;
        ~CreationGuard() { kernel.end_thread_creation(); }
    } creation{ *this };
    // Reap completed workers during ordinary operation, not just shutdown.
    host_threads.join_finished();
    ThreadStatePtr thread = std::make_shared<ThreadState>(get_next_uid(), *this, mem);
    if (thread->init(name, entry_point, init_priority, affinity_mask, stack_size, option, apart) < 0)
        return nullptr;

    ThreadParams params;
    params.kernel = this;
    params.thid = thread->id;
    params.host_token = host_threads.next_token();
    params.started = std::make_shared<ThreadStartHandshake>();
    {
        const std::lock_guard<std::mutex> lock(mutex);
        threads.emplace(thread->id, thread);
        if (is_threads_paused())
            paused_threads_status.emplace(thread->id, thread->pause_for_session());
        if (capture_active) {
            thread->request_world_stop();
            world_stopped_threads.push_back(thread);
        }
        // The worker's get_thread blocks on this lock, so it cannot disappear
        // from the guest registry before its joinable host handle is retained.
        std::shared_ptr<std::thread> host;
        try {
            host = std::make_shared<std::thread>([name = thread->name, &params] {
                set_host_thread_name(name);
                thread_function(&params);
            });
        } catch (const std::system_error &) {
            host.reset();
        }
        if (!host) {
            threads.erase(thread->id);
            paused_threads_status.erase(thread->id);
            std::erase(world_stopped_threads, thread);
            corenum_allocator.free_corenum(get_processor_id(*thread->cpu));
            thread_deleted_cond.notify_all();
            return nullptr;
        }
        host_threads.add(params.host_token, [host] { host->join(); });
    }
    params.started->wait();

    return thread;
}

ThreadStatePtr KernelState::create_thread_from_snapshot(MemState &mem, const ThreadState::Snapshot &snapshot, bool defer_start) {
    ThreadStatePtr thread = std::make_shared<ThreadState>(snapshot.id, *this, mem);

    thread->name = snapshot.name;
    thread->entry_point = snapshot.entry_point;
    thread->stack_size = snapshot.stack_size;
    if (snapshot.stack_addr) {
        thread->stack_guard = ThreadState::find_stack_guard(mem, snapshot.stack_addr);
        thread->stack = Block(snapshot.stack_addr, [&mem](Address addr) { free(mem, addr); });
    }
    if (snapshot.tls_addr)
        thread->tls = Block(snapshot.tls_addr, [&mem](Address addr) { free(mem, addr); });
    thread->priority = snapshot.priority;
    thread->affinity_mask = snapshot.affinity_mask;
    thread->init_priority = snapshot.priority;
    thread->init_affinity_mask = snapshot.affinity_mask;
    thread->start_tick = snapshot.start_tick;
    thread->last_vblank_waited = snapshot.last_vblank_waited;
    thread->status = ThreadStatus::dormant;
    thread->returned_value = snapshot.returned_value;

    const int core = corenum_allocator.new_corenum();
    thread->cpu = init_cpu(cpu_opt, snapshot.id, core, mem);
    thread->sched_ticket.cpu = thread->cpu.get();
    if (!thread->cpu) {
        corenum_allocator.free_corenum(core);
        return nullptr;
    }

    if (!defer_start)
        thread->apply_private_snapshot(snapshot);

    ThreadParams params;
    params.kernel = this;
    params.thid = thread->id;
    params.host_token = host_threads.next_token();
    params.started = std::make_shared<ThreadStartHandshake>();
    {
        const std::lock_guard<std::mutex> lock(mutex);
        threads.emplace(thread->id, thread);
        if (is_threads_paused())
            paused_threads_status.emplace(thread->id, thread->pause_for_session());
        if (capture_active) {
            thread->request_world_stop();
            world_stopped_threads.push_back(thread);
        }
        // The worker's get_thread blocks on this lock, so it cannot disappear
        // from the guest registry before its joinable host handle is retained.
        std::shared_ptr<std::thread> host;
        try {
            host = std::make_shared<std::thread>([name = thread->name, &params] {
                set_host_thread_name(name);
                thread_function(&params);
            });
        } catch (const std::system_error &) {
            host.reset();
        }
        if (!host) {
            threads.erase(thread->id);
            paused_threads_status.erase(thread->id);
            std::erase(world_stopped_threads, thread);
            corenum_allocator.free_corenum(get_processor_id(*thread->cpu));
            thread_deleted_cond.notify_all();
            return nullptr;
        }
        host_threads.add(params.host_token, [host] { host->join(); });
    }
    params.started->wait();

    return thread;
}

ThreadStatePtr KernelState::create_retained_thread_from_snapshot(MemState &mem, const ThreadState::Snapshot &snapshot) {
    auto thread = std::make_shared<ThreadState>(snapshot.id, *this, mem);
    thread->name = snapshot.name;
    thread->entry_point = snapshot.entry_point;
    thread->stack_size = snapshot.stack_size;
    thread->stack_guard = ThreadState::find_stack_guard(mem, snapshot.stack_addr);
    thread->stack = Block(snapshot.stack_addr, [&mem](Address addr) { free(mem, addr); });
    thread->tls = Block(snapshot.tls_addr, [&mem](Address addr) { free(mem, addr); });
    thread->priority = snapshot.priority;
    thread->affinity_mask = snapshot.affinity_mask;
    thread->init_priority = snapshot.priority;
    thread->init_affinity_mask = snapshot.affinity_mask;
    thread->start_tick = snapshot.start_tick;
    thread->last_vblank_waited = snapshot.last_vblank_waited;
    snapshot_thread_owners.emplace(snapshot.id, thread);
    return thread;
}

Ptr<Ptr<void>> KernelState::get_thread_tls_addr(MemState &mem, SceUID thread_id, int key) {
    Ptr<Ptr<void>> address(0);
    // magic numbers taken from decompiled source. There is 0x400 unused bytes of unknown usage
    if (key < 0x100 && key >= 0) {
        // a thread nearly always asks for its own slots: no lookup under the kernel's lock then
        const ThreadState *const caller = g_tls_guest_thread;
        if (caller && caller->id == thread_id)
            address = caller->tls.get_ptr<Ptr<void>>() + key;
        else
            address = get_thread(thread_id)->tls.get_ptr<Ptr<void>>() + key;
    } else {
        LOG_ERROR("Wrong tls slot index. TID:{} index:{}", thread_id, key);
    }
    return address;
}

void KernelState::request_process_exit(int res, std::optional<AppLaunchRequest> relaunch) {
    if (!process_exit_callback)
        return;
    process_exit_callback(res, std::move(relaunch));
    // The console never comes back from the call that ends the process. The host closes the game a little later on a thread
    // of its own; until then the caller stands here instead of running into whatever follows the call.
    if (ThreadState *const caller = g_tls_guest_thread) {
        while (caller->wait({ SCE_KERNEL_WAITTYPE_EVENT, 0 }, Deadline::max(), false)) {
        }
    }
}

void KernelState::process_exit() {
    std::unique_lock<std::mutex> lock(mutex);
    thread_deleted_cond.wait(lock, [this] {
        // An in-flight guest CreateThread may publish a child after an earlier
        // sweep. Its creator remains registered until the HLE call returns, and
        // the creator's removal wakes this predicate to stop the late child too.
        for (auto &[_, thread] : threads)
            thread->exit_delete(false);
        creation_changed.notify_all();
        return threads.empty();
    });
    lock.unlock();
    // Registry removal precedes host exit. Joining is the lifetime barrier for
    // TLS owners whose destructors can still free guest stack/TLS allocations.
    host_threads.join_all();
    snapshot_objects.clear();
    snapshot_thread_owners.clear();
    prepared_clib_mspaces.clear();
    sync_cache_generation.fetch_add(1, std::memory_order_acq_rel);
    clear_sync_primitive_thread_cache();
}

void KernelState::pause_threads() {
    const std::lock_guard<std::mutex> lock(mutex);
    session_pause_active.store(true, std::memory_order_release);
    for (auto &[_, thread] : threads) {
        const auto previous_status = thread->pause_for_session();
        paused_threads_status.try_emplace(thread->id, previous_status);
    }
}

void KernelState::resume_threads() {
    const std::lock_guard<std::mutex> lock(mutex);
    for (auto &[_, thread] : threads) {
        const auto paused = paused_threads_status.find(thread->id);
        if (paused != paused_threads_status.end())
            thread->resume_after_session_pause();
    }
    paused_threads_status.clear();
    session_pause_active.store(false, std::memory_order_release);
}

void KernelState::clear_paused_threads_state() {
    const std::lock_guard<std::mutex> lock(mutex);
    paused_threads_status.clear();
    session_pause_active.store(false, std::memory_order_release);
}

void KernelState::reset_world_stop_state() {
    const std::lock_guard<std::mutex> lock(mutex);
    world_stopped_threads.clear();
}

bool KernelState::begin_thread_creation() {
    ThreadState *caller = g_tls_guest_thread;
    std::unique_lock lock(mutex);
    const auto deleted = [&] {
        if (!caller)
            return false;
        const std::lock_guard thread_lock(caller->mutex);
        return caller->is_delete_requested();
    };
    while (capture_active && capture_owner != std::this_thread::get_id()) {
        if (caller) {
            // Serialize parking with resume_world: never install a freeze after
            // the capture owner has already reopened admission.
            caller->park_creation_for_capture();
            if (std::find_if(world_stopped_threads.begin(), world_stopped_threads.end(),
                    [&](const auto &thread) { return thread.get() == caller; })
                == world_stopped_threads.end())
                world_stopped_threads.push_back(threads.at(caller->id));
        }
        creation_changed.wait(lock, [&] { return !capture_active || deleted(); });
        if (deleted())
            return false;
        if (caller) {
            lock.unlock();
            // Respect a VM/debugger freeze that overlaps capture. No allocation
            // is in flight yet, so another capture need not drain this parking.
            caller->resume_creation_after_capture();
            lock.lock();
        }
    }
    if (deleted())
        return false;
    ++initializing_threads;
    return true;
}

void KernelState::end_thread_creation() {
    const std::lock_guard lock(mutex);
    assert(initializing_threads > 0);
    --initializing_threads;
    creation_changed.notify_all();
}

bool KernelState::is_capture_active() {
    const std::lock_guard lock(mutex);
    return capture_active;
}

KernelState::CaptureClock KernelState::capture_clock() {
    const std::lock_guard lock(mutex);
    if (captured_clock)
        return *captured_clock;
    return { std::chrono::steady_clock::now(), static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::high_resolution_clock::now().time_since_epoch()).count()) };
}

int KernelState::stop_world(SceUID except_id, std::chrono::milliseconds budget) {
    last_world_stop_epoch_ms.store(std::chrono::duration_cast<std::chrono::milliseconds>(
                                       std::chrono::steady_clock::now().time_since_epoch())
                                       .count(),
        std::memory_order_relaxed);
    const auto deadline = std::chrono::steady_clock::now() + budget;
    {
        std::unique_lock<std::mutex> lock(mutex);
        if (capture_active && capture_owner != std::this_thread::get_id())
            return 1;
        capture_active = true;
        captured_clock.reset();
        capture_owner = std::this_thread::get_id();
        creation_changed.notify_all();
        if (!creation_changed.wait_until(lock, deadline, [&] { return initializing_threads == 0; }))
            return 1;
        world_stopped_threads.clear();
        world_stopped_threads.reserve(threads.size());
        for (auto &[tid, thread] : threads) {
            if (tid != except_id)
                world_stopped_threads.push_back(thread);
        }
    }

    // Phase 1: flag + halt everyone first (halts latch, so none is lost)...
    for (const auto &thread : world_stopped_threads)
        thread->request_world_stop();

    // Phase 2: ...then wait for each to be provably outside the JIT, on a shared deadline.
    int not_parked = 0;
    for (const auto &thread : world_stopped_threads) {
        if (!thread->wait_world_stopped(deadline)) {
            ++not_parked;
            LOG_ERROR("Thread {} ({}) does not stop, its last call is 0x{:08X} from 0x{:08X}", thread->name, thread->id, thread->last_import_nid, thread->last_import_lr);
        }
    }
    if (!not_parked) {
        const std::lock_guard lock(mutex);
        captured_clock = CaptureClock{ std::chrono::steady_clock::now(), static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::high_resolution_clock::now().time_since_epoch()).count()) };
    }
    return not_parked;
}

void KernelState::log_thread_hang_dump() {
#if !defined(NDEBUG) || ECV_ORACLE
#ifndef NDEBUG
    if (!spdlog::default_logger_raw()->should_log(spdlog::level::err))
        return;
#endif

    std::vector<ThreadStatePtr> snapshot;
    {
        const std::lock_guard<std::mutex> lock(mutex);
        for (auto &[tid, t] : threads)
            snapshot.push_back(t);
    }

    std::string dump = fmt::format("HANG DUMP: {} guest thread(s)\n", snapshot.size());
    for (const auto &t : snapshot) {
        const ThreadStatus status = t->status;
        const char *status_str = (status == ThreadStatus::running) ? "run" : (status == ThreadStatus::waiting) ? "wait"
            : (status == ThreadStatus::suspended)                                                              ? "suspend"
                                                                                                               : "dormant";
        std::string line;
        if (status == ThreadStatus::running) {
            const uint32_t run_pc = read_pc(*t->cpu) & ~1u;
            line = fmt::format("thread {} ({}) status=run pc~0x{:X} lr~0x{:X} last_import_nid=0x{:08X} import_lr=0x{:X}", t->name, t->id, run_pc, read_lr(*t->cpu), t->last_import_nid, t->last_import_lr);
            for (int ri = 0; ri <= 12; ri++)
                line += fmt::format(" r{}=0x{:X}", ri, read_reg(*t->cpu, ri));
            uint32_t code[16];
            if (debug_safe_copy_guest(t->get_mem(), run_pc >= 32 ? run_pc - 32 : 0, code, sizeof(code))) {
                line += fmt::format("\n  code @0x{:X}:", run_pc >= 32 ? run_pc - 32 : 0);
                for (const uint32_t w : code)
                    line += fmt::format(" {:08X}", w);
            }
            line += "\n" + t->log_stack_traceback();
        } else {
            line = fmt::format("thread {} ({}) status={} PC=0x{:X} LR=0x{:X} last_import_nid=0x{:08X} import_lr=0x{:X} stack:\n{}", t->name, t->id, status_str, read_pc(*t->cpu), read_lr(*t->cpu), t->last_import_nid, t->last_import_lr, t->log_stack_traceback())
                + fmt::format(" waiting_type={}#{}", t->wait_target.type, t->wait_target.id);
        }
        LOG_ERROR("HANG DUMP: {}", line);
#if ECV_ORACLE && defined(__ANDROID__)
        for (size_t at = 0; at < line.size(); at += 1000)
            __android_log_print(ANDROID_LOG_INFO, "ECVLAB", "thread: %s", line.substr(at, 1000).c_str());
#endif
        dump += line + "\n";
    }

    const std::string cores = guest_sched_describe();
    LOG_ERROR("HANG DUMP: cores\n{}", cores);
#if ECV_ORACLE && defined(__ANDROID__)
    __android_log_print(ANDROID_LOG_INFO, "ECVLAB", "cores:\n%s", cores.c_str());
#endif
    dump += cores;
#if ECV_ORACLE && defined(__ANDROID__) && defined(__aarch64__)
    lab::native_stacks([&](const std::string &line) {
        __android_log_print(ANDROID_LOG_INFO, "ECVLAB", "native: %s", line.c_str());
        dump += line + "\n";
    });
#endif

    // ecv.log is truncated on relaunch, so also persist the dump where a restart cannot eat it
    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::ofstream hang_file("ecv_hangdump.log", std::ios::app);
    if (hang_file)
        hang_file << "==== " << std::put_time(std::localtime(&now), "%Y-%m-%d %H:%M:%S") << " ====\n"
                  << dump << std::endl;
#endif
}

void KernelState::resume_world() {
    const std::lock_guard<std::mutex> lock(mutex);
    // A rejected competing stop still unwinds its RAII scope. Only the host
    // that closed admission may release it, including after a partial stop.
    if (!capture_active || capture_owner != std::this_thread::get_id())
        return;
    for (const auto &thread : world_stopped_threads)
        thread->resume_from_world();
    world_stopped_threads.clear();
    capture_active = false;
    captured_clock.reset();
    capture_owner = {};
    creation_changed.notify_all();
}

void KernelState::deinit(MemState &mem) {
    stop_translating_ahead();
    process_exit();
    is_system_process = false;
    threads.clear();

    simple_events.clear();
    timers.clear();
    semaphores.clear();
    condvars.clear();
    lwcondvars.clear();
    mutexes.clear();
    lwmutexes.clear();
    rwlocks.clear();
    eventflags.clear();
    msgpipes.clear();
    callbacks.clear();

    loaded_modules.clear();
    loaded_sysmodules.clear();
    sysmodule_extra_loads.clear();
    first_thread_room.clear();
    sysmodule_rooms.clear();
    loaded_internal_sysmodules.clear();

    {
        std::lock_guard<std::mutex> lock(export_nids_mutex);
        export_nids.clear();
        export_nids_by_lib.clear();
        export_nid_owners.clear();
        func_binding_infos.clear();
        large_copy_entries.clear();
        var_binding_infos.clear();
        module_uid_by_nid.clear();
        nid_libraries.clear();
    }

    corenum_allocator.alloc.reset();
    corenum_allocator.alloc.set_maximum(0);

    obj_store.clear();

    tls_address = Ptr<const void>(0);
    tls_psize = 0;
    tls_msize = 0;

    thread_event_start = Ptr<const void>(0);
    thread_event_start_arg = 0;
    thread_event_end = Ptr<const void>(0);
    thread_event_end_arg = 0;

    codec_blocks.clear();

    halt_instruction = nullptr;
    halt_instruction_pc = 0;

    process_param = nullptr;
    client_vtable = Ptr<void>(0);
    shellsvc_client = Ptr<Address>(0);
    libc_dso_handle_main = Ptr<void>(0);

    debugger.deinit();

    next_uid = 1;

    paused_threads_status.clear();
    session_pause_active.store(false, std::memory_order_release);

    {
        // A capture (save state / page-table transition) left open would make every thread
        // creation of the next process wait in begin_thread_creation for a resume that never comes.
        const std::lock_guard<std::mutex> lock(mutex);
        if (capture_active || initializing_threads != 0 || !world_stopped_threads.empty())
            LOG_WARN("Session teardown: world stop left open (capture {}, {} creating, {} stopped); cleared",
                capture_active, initializing_threads, world_stopped_threads.size());
        capture_active = false;
        captured_clock.reset();
        capture_owner = {};
        initializing_threads = 0;
        world_stopped_threads.clear();
    }
    creation_changed.notify_all();

    // Per-process state that the next guest process must not inherit (B151).
    if (process_clock_pause.paused())
        LOG_WARN("Session teardown: the process clock was paused at stop; the next process starts it running");
    process_clock_pause.reset();
    clear_eventflag_setter_history();
    reset_process_exclusive_monitor();
    guest_sched_reset_process();
    for (auto &handler : exception_handlers)
        handler.store(0);
    // Handlers capture subsystem objects of this session (the renderer is destroyed
    // after this); each session registers its own before any guest thread waits.
    wait_resume_handlers.clear();
    callback_resume_handlers.clear();
    snapshot_callbacks.clear();
}

SceKernelModuleInfo *KernelState::find_module_by_addr(Address address) {
    const auto lock = std::lock_guard(mutex);
    for (auto &[_, mod] : loaded_modules) {
        for (auto &seg : mod->info.segments) {
            if (!seg.size)
                continue;
            if (seg.vaddr.address() <= address && address <= seg.vaddr.address() + seg.memsz) {
                return &mod->info;
            }
        }
    }
    return nullptr;
}

void KernelState::restore_snapshot_callbacks() {
    for (const auto &saved : snapshot_callbacks) {
        auto owner = get_thread(saved.owner);
        if (!owner) {
            const auto it = snapshot_thread_owners.find(saved.owner);
            if (it != snapshot_thread_owners.end())
                owner = it->second;
        }
        auto cb = std::make_shared<Callback>(saved.uid, saved.owner, owner, saved.name,
            Ptr<SceKernelCallbackFunction>(saved.function), Ptr<void>(saved.userdata));
        cb->apply_snapshot(saved.notification);
        callbacks.emplace(saved.uid, std::move(cb));
    }
    snapshot_callbacks.clear();
}
