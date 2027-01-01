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

#pragma once

#include <atomic>
#include <kernel/thread/thread_state.h>
#include <kernel/kernel_arith.h>
#include <kernel/rwlock_policy.h>
#include <kernel/thread/wait_queue.h>
#include <kernel/types.h>
#include <util/byte_ring_buffer.h>

#include <map>
#include <variant>

struct KernelState;

// Release this host thread's cached synchronization references.
void clear_sync_primitive_thread_cache();
void clear_eventflag_setter_history();

// NOTE: uid is copied to sync primitives here for debugging,
//       not really needed since they are put in std::map's
// Only an object created for it is found by its name (measured, program twin10).
constexpr bool can_be_opened(SceUInt32 attr) { return attr & 0x80; }

struct SyncPrimitive {
    SceUID uid{};
    uint32_t attr{};
    std::mutex mutex;
    char name[KERNELOBJECT_MAX_NAME_LENGTH + 1]{};
    virtual ~SyncPrimitive() = default;
    wake_order::Giver giver; // who made it ready last

    // The cache may inspect this flag without the lock; operations must recheck
    // through lock() before using any fields, including a guest work area.
    std::atomic<bool> deleted{ false };
    [[nodiscard]] std::unique_lock<std::mutex> lock() {
        std::unique_lock<std::mutex> guard(mutex);
        if (deleted.load(std::memory_order_relaxed))
            guard.unlock();
        return guard;
    }
    // Called once after extraction from the UID map, without the registry lock.
    void mark_deleted() {
        const std::lock_guard<std::mutex> guard(mutex);
        assert(!deleted.load(std::memory_order_relaxed));
        deleted.store(true, std::memory_order_relaxed);
        on_delete();
    }

protected:
    virtual void on_delete() = 0;
};

struct SimpleEvent : SyncPrimitive {
    struct WaitEntry {
        SceUInt32 pattern;
        SceUInt32 *result_pattern;
        SceUInt64 *user_data;
    };

    explicit SimpleEvent(SceUInt32 attr)
        : waiters(attr) {}

    WaitQueue<WaitEntry> waiters;
    SceUInt32 pattern = 0;
    SceUInt64 last_user_data = 0;

    bool auto_reset = false;
    bool cb_wakeup_only = false;

protected:
    void on_delete() override;
};

typedef std::shared_ptr<SimpleEvent> SimpleEventPtr;
typedef std::map<SceUID, SimpleEventPtr> SimpleEventPtrs;

struct Timer : SyncPrimitive {
    explicit Timer(SceUInt32 attr)
        : waiters(attr) {}

    // Only the first waiter waits for the next event, the others wait for their turn
    WaitQueue<std::monostate> waiters;

    bool is_started = false;
    bool is_repeat = false;
    bool is_pulse = false;
    bool event_set = false;
    uint64_t time = 0;
    // Host epoch translation only; raw GetTimerBase/SetTimerTime values persist.
    uint64_t elapsed_clock_bias = 0;
    uint64_t elapsed_time_at(uint64_t now) const { return kernel_arith::timer_elapsed(now, time, elapsed_clock_bias); }
    // sceKernelSetTimerTime: the counter reads `elapsed` at `now` and keeps running from there.
    void set_elapsed_time(uint64_t now, uint64_t elapsed) { kernel_arith::timer_set_elapsed(now, elapsed, time, elapsed_clock_bias); }
    void restore_elapsed_time(uint64_t now, uint64_t saved_elapsed) { elapsed_clock_bias = now - time - saved_elapsed; }
    void reset_time_base(uint64_t now) {
        time = now;
        elapsed_clock_bias = 0;
    }
    uint64_t next_event = 0;
    uint64_t event_interval = 0;

protected:
    void on_delete() override;
};

typedef std::shared_ptr<Timer> TimerPtr;
typedef std::map<SceUID, TimerPtr> TimerPtrs;

struct Semaphore : SyncPrimitive {
    struct WaitEntry {
        int32_t need_count;
    };

    explicit Semaphore(SceUInt32 attr)
        : waiters(attr) {}

    WaitQueue<WaitEntry> waiters;
    int max = 0;
    int val = 0;
    int init_val = 0;

    // Nobody goes past a thread that waits already, even when there is enough for it, unless the queue has its place before them.
    bool can_take(int count, int priority) { return val >= count && waiters.would_be_first(priority); }

protected:
    void on_delete() override;
};

typedef std::shared_ptr<Semaphore> SemaphorePtr;
typedef std::map<SceUID, SemaphorePtr> SemaphorePtrs;

struct Mutex : SyncPrimitive {
    struct WaitEntry {
        int32_t lock_count;
    };

    explicit Mutex(SceUInt32 attr)
        : waiters(attr) {}

    int init_count = 0;
    int lock_count = 0;
    SceUID owner = 0; // the thread that holds it, 0: nobody. Thread ids are never used again within a process
    WaitQueue<WaitEntry> waiters;
    Ptr<SceKernelLwMutexWork> workarea;

protected:
    void on_delete() override;
};

typedef std::shared_ptr<Mutex> MutexPtr;
typedef std::map<SceUID, MutexPtr> MutexPtrs;

// Who has the lock is in RWLockCore (kernel/rwlock_policy.h), with the rules of the console
struct RWLock : SyncPrimitive, RWLockCore<SceUID> {
    struct WaitEntry {
        bool is_write;
    };

    explicit RWLock(SceUInt32 attr)
        : waiters(attr) {}

    WaitQueue<WaitEntry> waiters;

    bool writer_queued() const {
        bool queued = false;
        waiters.for_each([&](const auto &waiter) { queued = queued || waiter.entry.is_write; });
        return queued;
    }

protected:
    void on_delete() override;
};

typedef std::shared_ptr<RWLock> RWLockPtr;
typedef std::map<SceUID, RWLockPtr> RWLockPtrs;

struct EventFlag : SyncPrimitive {
    struct WaitEntry {
        SceUInt32 wait_mode;
        SceUInt32 pattern;
        SceUInt32 *out_bits;
    };

    explicit EventFlag(SceUInt32 attr)
        : waiters(attr) {}

    WaitQueue<WaitEntry> waiters;
    int flags = 0;
    int init_flags = 0;

protected:
    void on_delete() override;
};

typedef std::shared_ptr<EventFlag> EventFlagPtr;
typedef std::map<SceUID, EventFlagPtr> EventFlagPtrs;

struct Condvar : SyncPrimitive {
    struct SignalTarget {
        enum class Type {
            Any, // signal any one waiting thread
            Specific, // signal a specific waiting thread (target_thread)
            All, // signal all waiting threads
        } type;

        SceUID thread_id; // for Type::One

        explicit SignalTarget(Type type)
            : type(type)
            , thread_id(0) {}
        SignalTarget(Type type, SceUID thread_id)
            : type(type)
            , thread_id(thread_id) {}
    };

    explicit Condvar(SceUInt32 attr)
        : waiters(attr) {}

    WaitQueue<std::monostate> waiters;
    MutexPtr associated_mutex;
    bool lightweight = false;

protected:
    void on_delete() override;
};
typedef std::shared_ptr<Condvar> CondvarPtr;
typedef std::map<SceUID, CondvarPtr> CondvarPtrs;

struct MsgPipe : SyncPrimitive {
    struct WaitEntry {
        char *data; // where the bytes of the waiting thread come from or go to
        SceSize size;
        SceSize done; // moved so far
        bool all; // it waits for all of them, otherwise the first byte is enough
        bool peek; // it only looks at them
    };

    MsgPipe(SceUInt32 attr, std::size_t bufSize)
        : receivers(attr)
        , data_buffer(bufSize) {}

    // TODO do senders respect priority?
    WaitQueue<WaitEntry> senders;
    WaitQueue<WaitEntry> receivers;
    ByteRingBuffer data_buffer;

    ~MsgPipe() override = default;

protected:
    void on_delete() override;
};

typedef std::shared_ptr<MsgPipe> MsgPipePtr;
typedef std::map<SceUID, MsgPipePtr> MsgPipePtrs;

enum class SyncWeight {
    Light, // lightweight
    Heavy // 'heavy'weight
};

// simple events
SceUID simple_event_create(KernelState &kernel, MemState &mem, const char *export_name, const char *name, SceUID thread_id, SceUInt32 attr, SceUInt32 init_pattern);
SceUID simple_event_find(KernelState &kernel, const char *export_name, const char *pName);
SceInt32 simple_event_waitorpoll(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID event_id, SceUInt32 wait_pattern, SceUInt32 *result_pattern, SceUInt64 *user_data, SceUInt32 *timeout, bool is_wait, bool callbacks);
SceInt32 simple_event_setorpulse(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID event_id, SceUInt32 pattern, SceUInt64 user_data, bool is_set);
SceInt32 simple_event_clear(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID event_id, SceUInt32 clear_pattern);
SceInt32 simple_event_delete(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID event_id);

// Timer
SceUID timer_create(KernelState &kernel, MemState &mem, const char *export_name, const char *name, SceUID thread_id, SceUInt32 attr);
SceUID timer_find(KernelState &kernel, const char *export_name, const char *pName);
SceInt32 timer_waitorpoll(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID event_id, SceUInt32 bit_pattern, SceUInt32 *result_pattern, SceUInt64 *user_data, SceUInt32 *timeout, bool is_wait, bool callbacks);
SceInt32 timer_clear(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID event_id, SceUInt32 clear_pattern);
SceInt32 timer_set(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID timer_handle, SceUID type, SceKernelSysClock *interval, SceInt32 repeats);
SceInt32 timer_start(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID timer_handle);
SceInt32 timer_stop(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID timer_handle);

// Mutex
// A module of the firmware runs in the kernel and gives attributes a game may not use; what is left means the same for both.
SceUInt mutex_attr_of_firmware(SceUInt attr);
SceUID mutex_create(KernelState &kernel, MemState &mem, const char *export_name, const char *name, SceUID thread_id, SceUInt attr, int init_count, Ptr<SceKernelLwMutexWork> workarea, SyncWeight weight);
SceUID mutex_find(KernelState &kernel, const char *export_name, const char *pName);
int mutex_lock(KernelState &kernel, MemState &mem, const char *export_name, SceUID thread_id, SceUID mutexid, int lock_count, unsigned int *timeout, SyncWeight weight, bool callbacks);
int mutex_try_lock(KernelState &kernel, MemState &mem, const char *export_name, SceUID thread_id, SceUID mutexid, int lock_count, SyncWeight weight);
void mutexes_of_ended_thread(KernelState &kernel, SceUID thread_id);
void rwlocks_of_ended_thread(KernelState &kernel, SceUID thread_id);
int mutex_unlock(KernelState &kernel, MemState &mem, const char *export_name, SceUID thread_id, SceUID mutexid, int unlock_count, SyncWeight weight);
int mutex_delete(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID mutexid, SyncWeight weight);
// The same for a thread that is in the middle of guest code: true if the lock was taken or given back, with nobody to wait for and nobody to
// wake. Otherwise, mistakes included, nothing has changed and the ordinary call has to do it.
bool mutex_lock_at_once(KernelState &kernel, MemState &mem, ThreadState &thread, SceUID mutexid, int lock_count, SyncWeight weight);
bool mutex_unlock_at_once(KernelState &kernel, MemState &mem, ThreadState &thread, SceUID mutexid, int unlock_count, SyncWeight weight);
// Likewise: a semaphore that has enough, or that nobody waits for; an event flag that is set already, or that nobody waits for
bool semaphore_wait_at_once(KernelState &kernel, ThreadState &thread, SceUID semaid, int need_count);
bool semaphore_signal_at_once(KernelState &kernel, ThreadState &thread, SceUID semaid, int signal);
bool eventflag_wait_at_once(KernelState &kernel, ThreadState &thread, SceUID event_id, SceUInt32 pattern, SceUInt32 mode, SceUInt32 *result);
bool eventflag_set_at_once(KernelState &kernel, ThreadState &thread, SceUID event_id, SceUInt32 pattern);
bool eventflag_clear_at_once(KernelState &kernel, ThreadState &thread, SceUID event_id, SceUInt32 pattern);
MutexPtr mutex_get(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID mutexid, SyncWeight weight);

// RWLock
SceUID rwlock_create(KernelState &kernel, MemState &mem, const char *export_name, const char *name, SceUID thread_id, SceUInt32 attr);
SceInt32 rwlock_lock(KernelState &kernel, MemState &mem, const char *export_name, SceUID thread_id, SceUID lock_id, uint32_t *timeout, bool is_write, bool callbacks);
SceInt32 rwlock_try_lock(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID lock_id, bool is_write);
SceInt32 rwlock_unlock(KernelState &kernel, MemState &mem, const char *export_name, SceUID thread_id, SceUID lock_id, bool is_write);
SceInt32 rwlock_delete(KernelState &kernel, MemState &mem, const char *export_name, SceUID thread_id, SceUID lock_id);

// Semaphore
SceUID semaphore_create(KernelState &kernel, const char *export_name, const char *name, SceUID thread_id, SceUInt attr, int init_val, int max_val, bool highest_may_be_0 = false);
SceUID semaphore_find(KernelState &kernel, const char *export_name, const char *pName);
SceInt32 semaphore_wait(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID semaId, SceInt32 needCount, SceUInt32 *pTimeout, bool callbacks);
int semaphore_signal(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID semaid, int signal, bool takes_negative = true);
int semaphore_delete(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID semaid);
int semaphore_cancel(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID semaid, SceInt32 setCount, SceUInt32 *pNumWaitThreads);

// Condition Variable
SceUID condvar_create(KernelState &kernel, MemState &mem, const char *export_name, const char *name, SceUID thread_id, SceUInt attr, SceUID assoc_mutexid, Ptr<SceKernelLwCondWork> workarea, SyncWeight weight);
int condvar_wait(KernelState &kernel, MemState &mem, const char *export_name, SceUID thread_id, SceUID condid, SceUInt *timeout, SyncWeight weight, bool callbacks);
int condvar_signal(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID condid, Condvar::SignalTarget signal_target, SyncWeight weight);
int condvar_delete(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID condid, SyncWeight weight);

// Event Flag
SceUID eventflag_clear(KernelState &kernel, const char *export_name, SceUID evfId, SceUInt32 bitPattern);
SceUID eventflag_create(KernelState &kernel, const char *export_name, SceUID thread_id, const char *pName, SceUInt32 attr, SceUInt32 initPattern);
SceUID eventflag_find(KernelState &kernel, const char *export_name, const char *pName);
SceInt32 eventflag_wait(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID evfId, SceUInt32 bitPattern, SceUInt32 waitMode, SceUInt32 *pResultPat, SceUInt32 *pTimeout, bool callbacks);
int eventflag_poll(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID event_id, unsigned int flags, unsigned int wait, unsigned int *outBits);
SceInt32 eventflag_set(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID evfId, SceUInt32 bitPattern);
SceInt32 eventflag_cancel(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID event_id, SceUInt32 pattern, SceUInt32 *num_wait_threads);
int eventflag_delete(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID event_id);

// Message Pipe
SceUID msgpipe_create(KernelState &kernel, const char *export_name, const char *name, SceUID thread_id, SceUInt attr, SceSize bufSize);
SceUID msgpipe_find(KernelState &kernel, const char *export_name, const char *pName);
SceSize msgpipe_recv(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID msgPipeId, SceUInt32 waitMode, void *pRecvBuf, SceSize recvSize, SceUInt32 *pTimeout, bool callbacks, SceSize *result_output = nullptr, bool bridge_result = false, SceSize *moved = nullptr);
SceSize msgpipe_send(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID msgPipeId, SceUInt32 waitMode, const void *pSendBuf, SceSize sendSize, SceUInt32 *pTimeout, bool callbacks, SceSize *result_output = nullptr, bool bridge_result = false, SceSize *moved = nullptr);
SceInt32 msgpipe_delete(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID msgpipe_id);

// Cancellation and deletion retain the existing per-type UID maps.
SceInt32 simple_event_cancel(KernelState &kernel, const char *export_name, SceUID event_id, SceUInt32 *num_wait_threads);
SceInt32 timer_cancel(KernelState &kernel, const char *export_name, SceUID timer_id, SceUInt32 *num_wait_threads);
SceInt32 timer_delete(KernelState &kernel, const char *export_name, SceUID timer_id);
SceInt32 mutex_cancel(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID mutex_id, SceInt32 new_count, SceUInt32 *num_wait_threads);
SceInt32 rwlock_cancel(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID rwlock_id, SceUInt32 *num_readers, SceUInt32 *num_writers, SceInt32 flag);
SceInt32 msgpipe_cancel(KernelState &kernel, const char *export_name, SceUID msgpipe_id, SceUInt32 *num_senders, SceUInt32 *num_receivers);
