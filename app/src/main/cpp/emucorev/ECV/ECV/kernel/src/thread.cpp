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

#include <cpu/functions.h>
#include <cpu/import_code.h>
#if ECV_ORACLE
#include <ecv_oracle.h>
#ifdef __ANDROID__
#include <android/log.h>
#include <sys/system_properties.h>
#endif
#endif
#include <kernel/thread/thread_state.h>

#include <kernel/guest_scheduler.h>
#include <kernel/state.h>
#include <mem/functions.h>
#include <mem/guest_layout.h>
#include <mem/ptr.h>
#include <util/align.h>

#include <util/log.h>

#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <utility>

static constexpr char stack_guard_mark[] = "EmuCoreV: page below a stack";

bool ThreadState::take_stack(MemState &mem, const int stack_size, const char *name, Block &guard, Block &stack) {
    const Address room = alloc_program(mem, stack_size + guest_layout::stack_guard_size, name);
    if (!room)
        return false;
    const auto release = [&mem](Address address) { free(mem, address); };
    stack = Block(split_first_page(mem, room), release);
    guard = Block(room, release);
    memcpy(guard.get_ptr<char>().get(mem), stack_guard_mark, sizeof(stack_guard_mark));
    return true;
}

Block ThreadState::find_stack_guard(MemState &mem, const Address stack) {
    if (stack < guest_layout::program_start + guest_layout::stack_guard_size)
        return nullptr;
    const Address address = stack - guest_layout::stack_guard_size;
    const AllocMemPage &page = mem.alloc_table[address / guest_layout::page];
    if (!page.allocated || page.size != 1 || memcmp(Ptr<char>(address).get(mem), stack_guard_mark, sizeof(stack_guard_mark)) != 0)
        return nullptr;
    return Block(address, [&mem](Address addr) { free(mem, addr); });
}

int ThreadState::init(const char *name, Ptr<const void> entry_point, int init_priority, SceInt32 affinity_mask, int stack_size, const SceKernelThreadOptParam *option, const bool apart) {
    // the stack size should be page-aligned
    stack_size = align(stack_size, KiB(4));

    this->name = name;
    this->entry_point = entry_point.address();
    returned_value = static_cast<uint32_t>(SCE_KERNEL_ERROR_DORMANT);

    const auto resolved_priority = kernel.resolve_thread_priority(init_priority);
    if (!resolved_priority)
        return SCE_KERNEL_ERROR_ILLEGAL_PRIORITY;
    priority = *resolved_priority;

    int core_num = kernel.corenum_allocator.new_corenum();
    if (core_num < 0) {
        LOG_ERROR("Out of core number to allocate, use 0");
        core_num = 0;
    }

    // the console stores the cores of the process for the default mask
    this->affinity_mask = affinity_mask; // 0: the game named no cores, it gets all and is told 0
    init_affinity_mask = this->affinity_mask;
    this->init_priority = priority;
    this->stack_size = stack_size;
    start_tick = rtc_get_ticks(kernel.base_tick.tick);
    last_vblank_waited = 0;

    cpu = init_cpu(kernel.cpu_opt, id, static_cast<std::size_t>(core_num), mem);
    if (!cpu) {
        return SCE_KERNEL_ERROR_ERROR;
    }
    sched_ticket.cpu = cpu.get();
    if (kernel.debugger.watch_code) {
        set_log_code(*cpu, true);
    }
    if (kernel.debugger.watch_memory) {
        set_log_mem(*cpu, true);
    }

    std::string alloc_name = fmt::format("Stack for thread {} (#{})", name, id);
    if (apart)
        stack = alloc_block(mem, stack_size, alloc_name.c_str());
    else
        take_stack(mem, stack_size, alloc_name.c_str(), stack_guard, stack);
    if (!stack)
        return SCE_KERNEL_ERROR_NO_MEMORY;
    memset(stack.get_ptr<void>().get(mem), 0xcc, stack_size);

    LOG_INFO("[THREAD] created \"{}\" (#{}) entry=0x{:X} prio={} affinity=0x{:X} stack=0x{:X}..0x{:X}", name, id, entry_point.address(), priority, affinity_mask, stack.get(), stack.get() + stack_size);

    alloc_name = fmt::format("TLS for thread {} (#{})", name, id);
    const size_t tls_size = KERNEL_TLS_SIZE + kernel.tls_msize;
    if (apart)
        tls = alloc_block(mem, tls_size, alloc_name.c_str());
    else
        tls = Block(alloc_program(mem, static_cast<uint32_t>(tls_size), alloc_name.c_str()), [&mem = mem](Address address) { if (address) free(mem, address); });
    if (!tls)
        return SCE_KERNEL_ERROR_NO_MEMORY;
    const Ptr<uint8_t> base_tls_ptr = tls.get_ptr<uint8_t>();
    memset(base_tls_ptr.get(mem), 0, tls_size);

    int *tls_array = tls.get_ptr<int>().get(mem);

    tls_array[TLS_PROCESS_ID] = 1; // stubbed. unused
    tls_array[TLS_THREAD_ID] = id;
    tls_array[TLS_SP_TOP] = stack.get();
    tls_array[TLS_SP_BOTTOM] = stack.get() + stack_size;
    tls_array[TLS_CURRENT_PRIORITY] = priority;
    tls_array[TLS_CPU_AFFINITY_MASK] = affinity_mask ? affinity_mask : static_cast<SceInt32>(kernel.process_cpu_affinity_mask());

    const Ptr<uint8_t> user_tls_ptr = base_tls_ptr + KERNEL_TLS_SIZE;
    write_tpidruro(*cpu, user_tls_ptr.address());
    write_tpidrurw(*cpu, 0);
    if (kernel.tls_address) {
        assert(kernel.tls_psize <= kernel.tls_msize);
        memcpy(user_tls_ptr.get(mem), kernel.tls_address.get(mem), kernel.tls_psize);
    }

    CPUContext ctx;
    ctx.set_sp(stack_top());
    // load_context() restores the CP15 state, so the initial context must carry
    // the TLS pointer written above or thread start would clear TPIDRURO.
    ctx.tpidruro = user_tls_ptr.address();
    if (option) {
        ctx.cpu_registers[0] = option->attr;
        ctx.cpu_registers[1] = option->size;
    }
    this->init_cpu_ctx = ctx;

    return 0;
}

int ThreadState::start(SceSize arglen, const Ptr<void> argp, bool run_entry_callback) {
    std::unique_lock<std::mutex> thread_lock(mutex);
    return start_locked(arglen, argp, run_entry_callback);
}

int ThreadState::start_locked(SceSize arglen, const Ptr<void> argp, bool run_entry_callback) {
    if (delete_requested)
        return SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID;
    if (status != ThreadStatus::dormant)
        return SCE_KERNEL_ERROR_NOT_DORMANT;

    run_start_callback = run_entry_callback;
    load_context(*cpu, init_cpu_ctx);
    write_pc(*cpu, entry_point);
    write_lr(*cpu, kernel.halt_instruction_pc);
    write_reg(*cpu, 0, arglen);

    // Copy data to stack
    if (argp && arglen > 0) {
        const Address data_addr = stack_alloc(*cpu, align(arglen, 8));
        memcpy(Ptr<uint8_t>(data_addr).get(mem), argp.get(mem), arglen);
        write_reg(*cpu, 1, data_addr);
    } else {
        write_reg(*cpu, 1, 0);
    }

#ifndef NDEBUG
    if (kernel.debugger.wait_for_debugger) {
        kernel.debugger.wait_for_debugger = false;
        debugger_suspended = true;
        status = ThreadStatus::suspended;
    } else
#endif
    {
        debugger_suspended = false;
        status = ThreadStatus::running;
    }
    loop_sync_needed.store(true, std::memory_order_release);
    note_waker();
    become_ready();
    note_helper();
    status_cond.notify_one();

    return SCE_KERNEL_OK;
}

// Guest thread scheduling: a guest thread runs guest code only while it holds one of the Vita's user
// cores (kernel/guest_scheduler.h has the model and its rules).
struct GuestCoreSlot {
    int core = -1;
    guest_sched::Ticket *ticket = nullptr; // of the guest thread this host thread runs
};

namespace {
void stop_guest_cpu(void *cpu) {
    stop(*static_cast<CPUState *>(cpu));
}

guest_sched::Scheduler g_sched(stop_guest_cpu);

thread_local GuestCoreSlot tls_slot;

void leaves_core() {
    if (g_tls_guest_thread)
        g_tls_guest_thread->progress->leaves_core();
}

void sched_acquire(int priority, SceInt32 affinity_mask) {
    if (tls_slot.core >= 0)
        return; // already ours until it blocks or somebody more important wants it
    const uint32_t cores = guest_sched::user_cores_of(affinity_mask);
    if (cores == 0)
        return; // system core only: not one of the game's cores
    bool waited = false;
    tls_slot.core = g_sched.acquire(*tls_slot.ticket, priority, cores, &waited);
    if (waited && g_tls_guest_thread)
        g_tls_guest_thread->progress->begins_anew();
}

void sched_maybe_yield() {
    if (tls_slot.core >= 0 && g_sched.may_have_to_yield(tls_slot.core) && g_sched.yield_if_wanted(*tls_slot.ticket)) {
        tls_slot.core = -1;
        leaves_core();
    }
}
} // namespace

void ThreadState::note_waker() {
    if (g_tls_guest_thread && g_tls_guest_thread != this) {
        waker.note(g_tls_guest_thread->progress);
        helpers.waited_for(g_tls_guest_thread->progress, *progress);
    }
}

void ThreadState::note_helper() {
    if (g_tls_guest_thread && g_tls_guest_thread != this && guest_sched::user_cores_of(affinity_mask) != 0)
        g_tls_guest_thread->helpers.note(*g_tls_guest_thread->progress, progress);
}

void ThreadState::become_ready() {
    if (!exiting() && !world_stop_requested && !vm_suspended && !debugger_suspended && !session_suspended)
        g_sched.make_ready(sched_ticket, priority, guest_sched::user_cores_of(affinity_mask));
}

void ThreadState::set_scheduling(int new_priority, SceInt32 new_affinity_mask) {
    const std::lock_guard<std::mutex> lock(mutex);
    priority = new_priority;
    affinity_mask = new_affinity_mask;
    int *const values = tls.get_ptr<int>().get(mem);
    values[TLS_CURRENT_PRIORITY] = new_priority;
    values[TLS_CPU_AFFINITY_MASK] = new_affinity_mask ? new_affinity_mask : static_cast<SceInt32>(kernel.process_cpu_affinity_mask());
    const uint32_t cores = guest_sched::user_cores_of(new_affinity_mask);
    g_sched.update(sched_ticket, new_priority, cores);
    if (cores == 0 && tls_slot.ticket == &sched_ticket)
        tls_slot.core = -1;
}

void guest_sched_reset_process() {
    // Called once every guest thread of the process has been joined. A core or waiter leaked by a
    // thread torn down mid-acquire would otherwise gate the next process's first thread forever (B151).
    const int leaked = g_sched.reset();
    if (leaked != 0)
        LOG_WARN("Session teardown: guest scheduler left {} holder(s)/waiter(s); cleared", leaked);
}

#if !defined(NDEBUG) || ECV_ORACLE
std::string guest_sched_describe() {
    std::string text;
    g_sched.look([&](void *cpu, int core, int priority, uint32_t cores, bool arrived) {
        text += fmt::format("{} thread {} priority {} cores {:03b}{}\n", core < 0 ? std::string("ready") : fmt::format("core {}", core),
            cpu ? static_cast<CPUState *>(cpu)->thread_id : -1, priority, cores, arrived ? " its host thread waits here" : "");
    });
    return text;
}
#endif

void guest_sched_release_for_block() {
    // Also the core or the place a waker has given it already: a wait that ended for nothing begins again.
    tls_slot.core = -1;
    leaves_core();
    if (tls_slot.ticket)
        g_sched.release(*tls_slot.ticket);
}

GuestHostWork::GuestHostWork() {
    leaves_core();
    if (tls_slot.core >= 0)
        g_sched.begin_host_work(*tls_slot.ticket);
}

GuestHostWork::~GuestHostWork() {
    // when another thread took the core over: like after a block, ready again at the back of the priority
    if (tls_slot.core >= 0 && !g_sched.end_host_work(*tls_slot.ticket))
        tls_slot.core = -1;
}

thread_local ThreadState *g_tls_guest_thread = nullptr;

#if ECV_ORACLE && defined(__ANDROID__)
// lab: debug.ecv.order 1 leaves the thread that was woken alone, 2 the helpers, 3 both; 4 more: tell what they cost (that takes a thread of
// the game longer than the order of two threads stands)
static int lab_order_off() {
    static std::atomic<int64_t> next = 0;
    static std::atomic<int> off = 0;
    const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    int64_t due = next.load(std::memory_order_relaxed);
    if (now >= due && next.compare_exchange_strong(due, now + 5000)) {
        char value[92] = {};
        __system_property_get("debug.ecv.order", value);
        off = std::atoi(value);
        if (off & 4)
            __android_log_print(ANDROID_LOG_INFO, "ECVLAB", "order: off %d, helpers: done %u, no time %u, enough %u; steps aside for wakers %u, at the last call %u, for helpers %u", off.load(),
                wake_order::Helpers<>::ends[0].exchange(0), wake_order::Helpers<>::ends[1].exchange(0), wake_order::Helpers<>::ends[2].exchange(0),
                wake_order::Waker<>::steps_aside.exchange(0), wake_order::Helpers<>::steps_last.exchange(0), wake_order::Helpers<>::steps_aside.exchange(0));
    }
    return off.load(std::memory_order_relaxed);
}
#endif

#if ECV_ORACLE
// For the device tests, which have a copy of their own of everything in a header: how often a woken thread went on although its waker had
// not been seen to (0: it was gone, 1: it had been on a processor, 2: it runs, 3: it was waited for too long). Begins anew.
uint32_t lab_waker_given_up(int why) {
    return wake_order::Waker<>::ends[why].exchange(0);
}
#endif

template <typename Nid>
void ThreadState::keep_order(Nid &&nid) {
#if ECV_ORACLE && defined(__ANDROID__)
    const int off = lab_order_off();
    if (!(off & 1))
        waker.look();
    if (off & 2)
        return;
#else
    waker.look();
#endif
    if (helpers.any() && wake_order::says_done(nid()))
        helpers.catch_up(*progress);
}

uint32_t ThreadState::called_import() const {
    if (cpu->svc & LEAF_SVC)
        return kernel.leaf_imports.nid(cpu->svc & ~LEAF_SVC);
    return *Ptr<uint32_t>(read_pc(*cpu) + 4).get(mem);
}

bool ThreadState::run_leaf_import(uint32_t leaf) {
    // First what run_loop has to look at between two calls: a pause or an exit, an exception handler, and a thread
    // that waits for this core (a guest polling the clock must still give it up).
    if (loop_sync_needed.load(std::memory_order_acquire) || cpu->abort_pending.load(std::memory_order_relaxed)
        || (core_slot->core >= 0 && g_sched.may_have_to_yield(core_slot->core)))
        return false;
    keep_order([&] { return kernel.leaf_imports.nid(leaf); });
    // no clear_exclusive: on the console these never enter the kernel (the ones that do see to it themselves)
    if (!kernel.leaf_imports.call(*kernel.leaf_imports.emuenv, *cpu, leaf, *this))
        return false;
    progress->call_done();
    // somebody it has just woken goes first: run_loop sees to it before the next guest instruction
    if (cpu->abort_pending.load(std::memory_order_relaxed) || (core_slot->core >= 0 && g_sched.may_have_to_yield(core_slot->core)))
        stop(*cpu);
    return true;
}

void ThreadState::run_loop() {
    bool guest_returned = false;

    g_tls_guest_thread = this;
    cpu->svc_owner = this;
    core_slot = &tls_slot;
    cpu->svc_in_place = [](void *owner, uint32_t leaf) { return static_cast<ThreadState *>(owner)->run_leaf_import(leaf); };
    // A callback runs on the core its thread has: only the end of the thread gives it up.
    struct TicketGuard {
        guest_sched::Ticket *const outer;
        ~TicketGuard() {
            if (!outer)
                guest_sched_release_for_block();
            tls_slot.ticket = outer;
        }
    } ticket_guard{ std::exchange(tls_slot.ticket, &sched_ticket) };

    set_current_cpu_state(cpu.get());
    struct CpuStateGuard {
        ~CpuStateGuard() { set_current_cpu_state(nullptr); }
    } cpu_state_guard;

    std::unique_lock<std::mutex> lock(mutex);
    ++call_level;
    const bool top_level = call_level == 1;
    if (top_level)
        progress->clock.store(wake_order::System::own_clock(), std::memory_order_relaxed);
    cpu->new_code = &progress->new_code;

    auto run_thread_end_callback = [&]() {
        if (!run_end_callback)
            return;
        run_end_callback = false;

        if (!kernel.thread_event_end)
            return;

        const ThreadStatus old_status = status;
        const uint32_t old_returned_value = returned_value;
        status = ThreadStatus::running;

        lock.unlock();
        const int ret = run_callback(kernel.thread_event_end.address(), { SCE_KERNEL_THREAD_EVENT_TYPE_END, static_cast<uint32_t>(id), 0, kernel.thread_event_end_arg }, CallbackPurpose::thread_end, { static_cast<uint32_t>(old_status), old_returned_value });
        if (ret != 0)
            LOG_WARN("Thread end event handler returned {}", log_hex(ret));
        lock.lock();

        status = old_status;
        returned_value = old_returned_value;
    };

    while (true) {
        if (top_level && restored_continuations_pending && !delete_requested) {
            if (!wait_for_guest_resume(lock)) break;
            update_status(ThreadStatus::running);
            lock.unlock();
            resume_restored_continuations();
            lock.lock();
        }
        // Check if this call-level is done (normal exit, guest return, or delete).
        if (exit_requested || guest_returned || delete_requested) {
            // Top-level fires the end callback and parks dormant
            if (top_level && status != ThreadStatus::dormant) {
                run_thread_end_callback();
                lock.unlock();
                mutexes_of_ended_thread(kernel, id);
                rwlocks_of_ended_thread(kernel, id);
                lock.lock();
                update_status(ThreadStatus::dormant);
            }
            // Return from nested levels to the top level (or completely if deleted)
            if (!top_level || delete_requested)
                break;
            exit_requested = false;
            guest_returned = false;
            // Status is now dormant: we'll park until the next start() or exit_delete().
        }

        // Park until we have something to do.
        if (status != ThreadStatus::running) {
            guest_sched_release_for_block();
            status_cond.wait(lock, [&] {
                return status == ThreadStatus::running || delete_requested || (top_level && restored_continuations_pending);
            });
            continue;
        }

        // Fire the thread-start event once per start.
        if (run_start_callback) {
            run_start_callback = false;
            lock.unlock();
            if (kernel.thread_event_start) {
                const int ret = run_callback(kernel.thread_event_start.address(), { SCE_KERNEL_THREAD_EVENT_TYPE_START, static_cast<uint32_t>(id), 0, kernel.thread_event_start_arg }, CallbackPurpose::thread_start);
                if (ret != 0)
                    LOG_WARN("Thread start event handler returned {}", log_hex(ret));
            }
            lock.lock();
        }

        // Active JIT loop. Lock held on entry and exit; unlocked only around run/step.
        while (!delete_requested && !exit_requested && !guest_returned && status == ThreadStatus::running) {
            // Check both freeze reasons before the next guest quantum, including
            // callback frames entered after an HLE wait.
            if (!wait_for_guest_resume(lock))
                break;

            const bool do_step = single_stepping;
            if (do_step)
                single_stepping = false;

            loop_sync_needed.store(false, std::memory_order_release);
            lock.unlock();

            int res = 0;
            bool probe_handled = false;
            do {
                probe_handled = false;
                // Take a user core before running any guest code
                sched_acquire(priority, affinity_mask);
                waker.look();

                // Single step or run
                res = do_step ? step(*cpu) : run(*cpu);

                // handle svc call if this was what stopped the cpu
                if (cpu->svc_called) {
                    const uint32_t nid = called_import();
                    // Preserve the import entry location lazily; snapshot registers only if a wait/freeze captures them.
                    last_import_nid = nid;
                    last_import_lr = read_lr(*cpu);
                    last_import_context_valid = false;
                    keep_order([&] { return nid; });
                    kernel.call_import(*cpu, nid, id);
                    clear_exclusive(*cpu);
                    progress->call_done();
                }

                // hold the core across the HLE call; give it up when somebody more important is ready
                sched_maybe_yield();

                // handle pending abort (exception handler from page fault)
                if (cpu->abort_pending.load(std::memory_order_relaxed) && cpu->abort_pending.exchange(false))
                    dispatch_abort(*cpu);

                // Cue Probe
#if !defined(NDEBUG) || ECV_ORACLE
                bool probe_thumb = false;
                if (!do_step && hit_breakpoint(*cpu) && kernel.debugger.is_probe(read_pc(*cpu) & ~1u, probe_thumb)) {
                    const uint32_t probe_pc = read_pc(*cpu) & ~1u;
                    bool probe_hooked = false;
#if ECV_ORACLE
#ifndef NDEBUG
                    probe_hooked = ecv::oracle::on_probe(kernel, mem, *cpu, probe_pc);
#endif
#ifdef __ANDROID__
                    // lab: `lab-probe` (display.cpp): the registers, and the texts they point to
                    std::string seen = fmt::format("{:08x} {} lr={:08x} sp={:08x}", probe_pc, name, read_lr(*cpu), read_sp(*cpu));
                    for (int ri = 0; ri <= 12; ri++) {
                        const uint32_t value = read_reg(*cpu, ri);
                        seen += fmt::format(" r{}={:x}", ri, value);
                        char text[161] = {};
                        if (value >= 0x10000 && debug_safe_copy_guest(mem, value, text, sizeof(text) - 1)) {
                            size_t letters = 0;
                            while (letters < sizeof(text) - 1 && text[letters] >= 0x20 && text[letters] < 0x7f)
                                ++letters;
                            text[letters] = 0;
                            if (letters >= 4)
                                seen += fmt::format("'{}'", text);
                        }
                    }
                    __android_log_print(ANDROID_LOG_INFO, "ECVLAB", "probe: %s", seen.c_str());
                    probe_hooked = true;
#endif
#endif
                    if (!probe_hooked && spdlog::default_logger_raw()->should_log(spdlog::level::err)) {
                        std::string ctx = fmt::format("[CUEPROBE] pc=0x{:08X} thread='{}' ({})", probe_pc, name, id);
                        for (int ri = 0; ri <= 12; ri++)
                            ctx += fmt::format(" r{}=0x{:08X}", ri, read_reg(*cpu, ri));
                        ctx += fmt::format(" sp=0x{:08X} lr=0x{:08X}", read_sp(*cpu), read_lr(*cpu));
                        std::set<uint32_t> dump_bases;
                        for (const int ri : { 0, 1, 4, 5, 6, 7 })
                            dump_bases.insert(read_reg(*cpu, ri) & ~3u);
                        dump_bases.insert(read_sp(*cpu) & ~3u);
                        for (const uint32_t base : dump_bases) {
                            // Bitmap validity != host accessibility
                            uint32_t words[48];
                            if (!debug_safe_copy_guest(mem, base, words, sizeof(words)))
                                continue;
                            ctx += fmt::format("\n[CUEPROBE] mem 0x{:08X}:", base);
                            for (const uint32_t w : words)
                                ctx += fmt::format(" {:08X}", w);
                        }
                        LOG_ERROR("{}\n{}", ctx, log_stack_traceback());
                    }
                    {
                        const std::lock_guard<std::mutex> probe_guard(kernel.debugger.probe_step_mutex);
                        kernel.debugger.remove_breakpoint(mem, probe_pc);
                        step(*cpu);
                        kernel.debugger.add_breakpoint(mem, probe_pc, probe_thumb);
                    }
                    if (cpu->svc_called) {
                        const uint32_t nid = called_import();
                        last_import_nid = nid;
                        last_import_lr = read_lr(*cpu);
                        last_import_context_valid = false;
                        kernel.call_import(*cpu, nid, id);
                        clear_exclusive(*cpu);
                    }
                    probe_handled = true;
                }
#endif
            } while (!do_step && res == 0 && cpu->svc_called && !loop_sync_needed.load(std::memory_order_acquire) && (!hit_breakpoint(*cpu) || probe_handled));

            lock.lock();

            if (do_step || suspend_requested || vm_suspended || world_stop_requested || session_suspended || (hit_breakpoint(*cpu) && !probe_handled)) {
                suspend_requested = false;
                if (do_step || (hit_breakpoint(*cpu) && !probe_handled))
                    debugger_suspended = true;
                if (world_stop_requested)
                    world_stopped = true;
                update_status(ThreadStatus::suspended);
            }

            // Guest function for this run_loop returned (or errored).
            if (res != 0) {
                if (res < 0) {
                    LOG_ERROR("Thread {} ({}) experienced a cpu error.", name, cpu->thread_id);
                    returned_value = 0xDEADDEAD;
                } else {
                    // Halt-sentinel (res = 1): guest function returned cleanly.
                    returned_value = read_reg(*cpu, 0);
                }
                guest_returned = true;
            }
        }
    }

    --call_level;
}

void ThreadState::dispatch_abort(CPUState &cpu) {
    const uint32_t fault_addr = cpu.abort_fault_addr.load();
    // DABT = type 0
    const Address handler = kernel.exception_handlers[0].load();
    if (!handler)
        return;

    // Build KuKernelAbortContext on guest stack for the handler to read.
    // Note: by the time we get here, the page has already been unprotected
    // by the protect_tree mechanism, and the CPU may have executed past
    // the faulting instruction. The handler is called as a notification;
    // we don't restore from AbortContext afterward.
    // { r0-r12, sp, lr, pc, FAR } = 17 uint32_t = 68 bytes
    const uint32_t ctx_size = 17 * 4;
    const uint32_t sp_orig = read_sp(cpu);
    const uint32_t sp_aligned = align_down(sp_orig - ctx_size, 8);

    auto *ctx = Ptr<uint32_t>(sp_aligned).get(*cpu.mem);
    for (int i = 0; i < 13; i++)
        ctx[i] = read_reg(cpu, i);
    ctx[13] = sp_aligned + ctx_size;
    ctx[14] = read_lr(cpu);
    ctx[15] = read_pc(cpu);
    ctx[16] = fault_addr;

    LOG_DEBUG("DABT handler=0x{:08X} FAR=0x{:08X} PC=0x{:08X} SP=0x{:08X} sp_aligned=0x{:08X}",
        handler, fault_addr, ctx[15], sp_orig, sp_aligned);

    // run_callback saves/restores full CPU context internally
    run_callback(handler, { sp_aligned }, CallbackPurpose::abort_handler);
}

uint32_t ThreadState::run_guest_function(Address callback_address, SceSize args, const Ptr<void> argp) {
    // save the previous entry point, just in case
    const auto old_entry_point = entry_point;
    entry_point = callback_address;

    start(args, argp);
    {
        guest_sched_release_for_block();
        std::unique_lock<std::mutex> lock(mutex);
        status_cond.wait(lock, [&]() { return status == ThreadStatus::dormant; });
    }

    entry_point = old_entry_point;
    return returned_value;
}

bool ThreadState::try_start_guest_function(Address callback_address, SceSize args, Address &previous_entry) {
    // Session pause admission and callback start share the registry -> thread
    // lock order, so a dormant callback cannot slip through a borrowed pause.
    const std::lock_guard registry_lock(kernel.mutex);
    const std::lock_guard lock(mutex);
    if (kernel.is_threads_paused() || !cpu || status != ThreadStatus::dormant || delete_requested || exit_requested
        || world_stop_requested || vm_suspended || debugger_suspended || session_suspended)
        return false;
    previous_entry = entry_point;
    entry_point = callback_address;
    return start_locked(args, {}, false) == SCE_KERNEL_OK;
}

bool ThreadState::guest_function_finished(std::chrono::milliseconds budget) {
    std::unique_lock lock(mutex);
    status_cond.wait_for(lock, budget, [&] { return status == ThreadStatus::dormant || delete_requested; });
    return status == ThreadStatus::dormant;
}

bool ThreadState::finish_guest_function(Address previous_entry) {
    const std::lock_guard lock(mutex);
    if (status != ThreadStatus::dormant)
        return false;
    entry_point = previous_entry;
    return true;
}

ThreadState::ThreadState(SceUID id, KernelState &kernel, MemState &mem)
    : id(id)
    , kernel(kernel)
    , mem(mem) {
}

ThreadState::~ThreadState() {
    if (g_sched.forget(sched_ticket))
        LOG_WARN("[GUEST-SCHED] thread \"{}\" (#{} prio {}) destroyed while still holding a core - a release path is missing", name, id, priority);
}

Address ThreadState::stack_top() const {
    return stack.get() + stack_size;
}

ThreadState::Snapshot ThreadState::capture_snapshot() const {
    // Obtain the registry clock before the thread lock (registry -> thread order).
    const auto snapshot_time = kernel.capture_clock().steady;
    const std::lock_guard lock(mutex);
    Snapshot snapshot;
    snapshot.id = id;
    snapshot.name = name;
    snapshot.entry_point = entry_point;
    snapshot.stack_addr = stack.get();
    snapshot.stack_size = stack_size;
    snapshot.tls_addr = tls.get();
    snapshot.priority = priority;
    snapshot.affinity_mask = affinity_mask;
    snapshot.start_tick = start_tick;
    snapshot.last_vblank_waited = last_vblank_waited;
    snapshot.status = status;
    if ((world_stop_requested || session_suspended) && status == ThreadStatus::suspended && !vm_suspended && !debugger_suspended)
        snapshot.status = wait_continuations.empty() || !callback_frames.empty() ? ThreadStatus::running : ThreadStatus::waiting;
    snapshot.returned_value = returned_value;
    snapshot.context = cpu ? save_context(*cpu) : retained_cpu_context;
    snapshot.init_context = init_cpu_ctx;
    snapshot.signal_pending = signal_pending;
    snapshot.wake_pending = wake_pending;
    snapshot.callbacks_pending = callbacks_pending;
    snapshot.debugger_suspended = debugger_suspended;
    snapshot.callback_cursor = callback_cursor;
    snapshot.exit_requested = exit_requested;
    snapshot.delete_requested = delete_requested;
    snapshot.vm_suspended = vm_suspended;
    snapshot.single_stepping = single_stepping;
    snapshot.run_start_callback = run_start_callback;
    snapshot.run_end_callback = run_end_callback;
    snapshot.is_processing_callbacks = is_processing_callbacks;
    snapshot.call_level = call_level; // diagnostic only: host frames are rebuilt
    for (const auto &ref : callbacks) snapshot.callback_uids.push_back(ref.uid);
    const auto now = snapshot_time;
    for (const auto &record : wait_continuations) {
        const std::lock_guard guard(record->mutex);
        auto wait = record->state;
        wait.infinite = record->deadline == Deadline::max();
        const auto left = std::chrono::duration_cast<std::chrono::microseconds>(record->deadline - now).count();
        wait.remaining_us = !wait.infinite && left > 0 ? static_cast<uint64_t>(left) : 0;
        snapshot.waits.push_back(wait);
    }
    for (const auto &frame : callback_frames) snapshot.callback_frames.push_back(*frame);
    return snapshot;
}

void ThreadState::apply_private_snapshot(const Snapshot &snapshot) {
    const std::lock_guard lock(mutex);
    init_cpu_ctx = snapshot.init_context;
    retained_cpu_context = snapshot.context;
    returned_value = snapshot.returned_value;
    exit_requested = snapshot.exit_requested;
    delete_requested = snapshot.delete_requested;
    vm_suspended = snapshot.vm_suspended;
    debugger_suspended = snapshot.debugger_suspended;
    session_suspended = false;
    single_stepping = snapshot.single_stepping;
    run_start_callback = snapshot.run_start_callback;
    run_end_callback = snapshot.run_end_callback;
    is_processing_callbacks = snapshot.is_processing_callbacks;
    callback_cursor = snapshot.callback_cursor;
    signal_pending = snapshot.signal_pending;
    wake_pending = snapshot.wake_pending;
    callbacks_pending = snapshot.callbacks_pending;
    callbacks.clear();
    for (const auto uid : snapshot.callback_uids) {
        const auto it = kernel.callbacks.find(uid);
        callbacks.push_back({ uid, it == kernel.callbacks.end() ? std::weak_ptr<Callback>{} : it->second });
        if (it != kernel.callbacks.end() && it->second->get_num_notifications() != 0)
            callbacks_pending = true;
    }
    wait_continuations.clear();
    callback_frames.clear();
    next_continuation_sequence = 1;
    for (const auto &saved : snapshot.waits) {
        auto record = std::make_shared<WaitContinuation>();
        record->state = saved;
        record->resuming = true;
        wait_continuations.push_back(record);
        next_continuation_sequence = std::max(next_continuation_sequence, saved.frame_sequence + 1);
    }
    for (const auto &saved : snapshot.callback_frames) {
        callback_frames.push_back(std::make_shared<CallbackContinuationSnapshot>(saved));
        next_continuation_sequence = std::max(next_continuation_sequence, saved.frame_sequence + 1);
    }
    restored_continuations_pending = !wait_continuations.empty() || !callback_frames.empty();
    if (cpu) load_context(*cpu, snapshot.context);
    // call_level belongs to the live C++ stack, never to the serialized guest.
    update_status(snapshot.status);
}

std::string ThreadState::log_stack_traceback() const {
    constexpr Address START_OFFSET = 0;
    constexpr Address END_OFFSET = 1024;
    std::string str;
    const Address sp = read_sp(*cpu);
    // A thread whose sp is near null (i.e. never started, or a non-guest/host thread) has no walkable stack
    if (sp < 0x1000)
        return str;
    for (Address addr = sp - START_OFFSET; addr <= sp + END_OFFSET; addr += 4) {
        uint32_t value;
        if (!debug_safe_copy_guest(mem, addr, &value, sizeof(value)))
            continue;
        const auto mod = kernel.find_module_by_addr(value);
        if (mod)
            fmt::format_to(std::back_inserter(str), "0x{:X} (module: {})\n", value, mod->module_name);
    }
    return str;
}
