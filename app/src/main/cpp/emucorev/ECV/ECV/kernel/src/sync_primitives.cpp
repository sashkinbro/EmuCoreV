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

#include <chrono>
#include <cpu/functions.h>
#include <kernel/evf_setter_history.h>
#include <kernel/state.h>
#include <kernel/sync_primitives.h>
#include <util/guest_clock.h>
#include <kernel/thread/thread_state.h>

#include <algorithm>
#include <array>
#include <kernel/types.h>
#include <optional>
#include <set>
#include <util/lock_and_find.h>
#include <util/log.h>

static constexpr bool LOG_SYNC_PRIMITIVES = false;

// ***********
// * Helpers *
// ***********

// The attributes the console takes; any other bit is SCE_KERNEL_ERROR_ILLEGAL_ATTR there (every bit tried, program twin6).
namespace allowed_attr {
constexpr SceUInt32 semaphore = 0x2080, event_flag = 0x3080, mutex = 0x2086, lw_mutex = 0x2002, cond = 0x2080, lw_cond = 0x2000,
                    rwlock = 0x2086, msg_pipe = 0x098F, event = 0x2980;
}

inline static int unknown_mutex_id(const char *export_name, SyncWeight weight) {
    if (weight == SyncWeight::Light)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_LW_MUTEX_ID);
    return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_MUTEX_ID);
}

inline static int unknown_cond_id(const char *export_name, SyncWeight weight) {
    if (weight == SyncWeight::Light)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_LW_COND_ID);
    return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_COND_ID);
}

inline static MutexPtrs &get_mutexes(KernelState &kernel, SyncWeight weight) {
    return weight == SyncWeight::Light ? kernel.lwmutexes : kernel.mutexes;
}

inline static CondvarPtrs &get_condvars(KernelState &kernel, SyncWeight weight) {
    return weight == SyncWeight::Light ? kernel.lwcondvars : kernel.condvars;
}

namespace {

// every thread that EVER set each flag: the provable-cycle breaker needs "who could wake this"
EventFlagSetterHistory evf_setters;

void record_eventflag_setter(SceUID evf, SceUID thread) {
    evf_setters.record(evf, thread);
}

// Per-thread cache of the sync objects this thread used last, so a hot wait/signal does not take the global kernel mutex.
// `registry` (the UID map of one kind and weight) takes the place of the kind: UIDs are never reused within a kernel generation.
struct SyncCacheEntry {
    SceUID uid = 0;
    const void *registry = nullptr;
    uint64_t kernel_identity = 0;
    uint64_t generation = 0;
    std::weak_ptr<SyncPrimitive> ptr;
};
thread_local std::array<SyncCacheEntry, 16> g_mutex_cache;
thread_local uint32_t g_mutex_cache_next = 0;
} // namespace

void clear_eventflag_setter_history() {
    // UIDs restart at 1 in the next guest process; its hang breaker must not reason
    // with this process's setters (B151).
    evf_setters.clear();
}

void clear_sync_primitive_thread_cache() {
    g_mutex_cache = {};
    g_mutex_cache_next = 0;
}

// Weak entries cannot retain an object (and its guest memory) after shutdown.
// Identity distinguishes KernelState instances; generation invalidates reused
// UIDs when the same kernel is restored or relaunched. A deleted object is
// never returned: deletion marks it before the next lookup can see it, and
// operations recheck through lock() anyway.
template <class Objects>
static typename Objects::mapped_type cached_wait_object(KernelState &kernel, SceUID uid, const Objects &objects) {
    using ObjPtr = typename Objects::mapped_type;
    const auto generation = kernel.sync_cache_generation.load(std::memory_order_acquire);
    for (const auto &entry : g_mutex_cache) {
        if (entry.uid == uid && entry.registry == &objects
            && entry.kernel_identity == kernel.sync_cache_identity && entry.generation == generation) {
            auto object = entry.ptr.lock();
            if (object && !object->deleted.load(std::memory_order_relaxed))
                return std::static_pointer_cast<typename ObjPtr::element_type>(object);
        }
    }
    return nullptr;
}

// The side that signals, sets, clears or releases: the same cache, but never the object of a wait that is being
// restored (that one is owned by the continuation and may already be deleted for everybody else).
template <class Objects>
static typename Objects::mapped_type find_sync_object(KernelState &kernel, SceUID uid, Objects &objects) {
    if (auto cached = cached_wait_object(kernel, uid, objects))
        return cached;
    auto object = lock_and_find(uid, objects, kernel.mutex);
    if (object) {
        const auto generation = kernel.sync_cache_generation.load(std::memory_order_acquire);
        g_mutex_cache[g_mutex_cache_next++ % g_mutex_cache.size()] = { uid, &objects, kernel.sync_cache_identity, generation, object };
    }
    return object;
}

template <class Objects>
static typename Objects::mapped_type find_wait_object(KernelState &kernel, SceUID uid, Objects &objects) {
    if (g_tls_guest_thread) {
        if (auto object = g_tls_guest_thread->restoring_wait_object(uid))
            return std::static_pointer_cast<typename Objects::mapped_type::element_type>(object);
    }
    return find_sync_object(kernel, uid, objects);
}

inline static MutexPtr find_mutex(KernelState &kernel, SceUID mutexid, SyncWeight weight) {
    // mutexes are the hottest: the cache is tried before anything else
    auto &objects = get_mutexes(kernel, weight);
    if (auto cached = cached_wait_object(kernel, mutexid, objects))
        return cached;
    return find_wait_object(kernel, mutexid, objects);
}

// Returns the condition variable with this id, or null.
inline static CondvarPtr find_condvar(KernelState &kernel, SceUID condid, SyncWeight weight) {
    return find_wait_object(kernel, condid, get_condvars(kernel, weight));
}

// The object with this id from those the thread used last, without counting references: the thread keeps it alive until
// the place is taken by another. A deleted one is refused here or by its lock().
template <class Objects>
static typename Objects::mapped_type::element_type *recent_object(KernelState &kernel, ThreadState &thread, SceUID uid, const Objects &objects) {
    using Object = typename Objects::mapped_type::element_type;
    const uint64_t generation = kernel.sync_cache_generation.load(std::memory_order_acquire);
    const auto place_of = [&thread](SceUID id) -> ThreadState::RecentObject & { return thread.recent_objects[static_cast<uint32_t>(id) & (thread.recent_objects.size() - 1)]; };
    auto &recent = place_of(uid);
    SyncPrimitive *const object = recent.object.get();
    if (object && object->uid == uid && recent.registry == &objects && recent.generation == generation && !object->deleted.load(std::memory_order_relaxed))
        return static_cast<Object *>(object);
    auto found = lock_and_find(uid, objects, kernel.mutex);
    Object *const result = found.get();
    if (result && object && object->uid != uid && recent.generation == generation && !object->deleted.load(std::memory_order_relaxed)
        && ++thread.recent_objects_pushed_out > thread.recent_objects.size() && thread.recent_objects.size() < ThreadState::recent_objects_most) {
        thread.recent_objects_pushed_out = 0;
        std::vector<ThreadState::RecentObject> before(thread.recent_objects.size() * 2);
        before.swap(thread.recent_objects);
        for (auto &known : before)
            if (known.object)
                place_of(known.object->uid) = std::move(known);
    }
    place_of(uid) = { std::move(found), &objects, generation };
    return result;
}

// Never wait for an object lock while holding the registry lock. A lookup
// already in flight is serialized with deletion by the object's liveness check.
template <typename T>
static bool remove_sync_object(std::map<SceUID, std::shared_ptr<T>> &objects, std::mutex &registry_mutex, SceUID uid) {
    std::shared_ptr<T> object;
    {
        const std::lock_guard<std::mutex> guard(registry_mutex);
        const auto it = objects.find(uid);
        if (it == objects.end())
            return false;
        object = std::move(objects.extract(it).mapped());
    }
    object->mark_deleted();
    return true;
}

// The calling thread has made the object ready, perhaps for somebody who comes later. Under its lock.
static void made_ready(SyncPrimitive &object) {
    static const std::shared_ptr<wake_order::Progress> nobody;
    object.giver.is(g_tls_guest_thread ? g_tls_guest_thread->progress : nobody);
}

// `thread` takes what is there and does not have to wait. Under the lock of the object.
static void takes_at_once(const SyncPrimitive &object, ThreadState &thread) { thread.takes_from(object.giver); }

void SimpleEvent::on_delete() { waiters.wake_all(SCE_KERNEL_ERROR_WAIT_DELETE); }
void Timer::on_delete() { waiters.wake_all(SCE_KERNEL_ERROR_WAIT_DELETE); }
void Semaphore::on_delete() { waiters.wake_all(SCE_KERNEL_ERROR_WAIT_DELETE); }
void Mutex::on_delete() {
    waiters.wake_all(SCE_KERNEL_ERROR_WAIT_DELETE);
    owner = 0;
}
void RWLock::on_delete() { waiters.wake_all(SCE_KERNEL_ERROR_WAIT_DELETE); }
void EventFlag::on_delete() { waiters.wake_all(SCE_KERNEL_ERROR_WAIT_DELETE); }
void Condvar::on_delete() {
    waiters.wake_all(lightweight ? SCE_KERNEL_ERROR_WAIT_DELETE_LW_COND : SCE_KERNEL_ERROR_WAIT_DELETE_COND);
}
void MsgPipe::on_delete() {
    senders.wake_all(SCE_KERNEL_ERROR_WAIT_DELETE);
    receivers.wake_all(SCE_KERNEL_ERROR_WAIT_DELETE);
}

// *****************
// * Simple events *
// *****************

// A program may use only the upper eight bits of an event; the console marks an event that has any of them with bit 2.
static constexpr SceUInt32 simple_event_user_bits = 0xFF000000;
static constexpr SceUInt32 simple_event_with_mark(SceUInt32 pattern) {
    return pattern ? pattern | 4 : 0;
}

SceUID simple_event_create(KernelState &kernel, MemState &mem, const char *export_name, const char *name, SceUID thread_id, SceUInt32 attr, SceUInt32 init_pattern) {
    if (!name)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);
    if (attr & ~allowed_attr::event)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ATTR);
    if ((strlen(name) > 31) && ((attr & 0x80) == 0x80)) {
        return RET_ERROR(SCE_KERNEL_ERROR_UID_NAME_TOO_LONG);
    }

    if (init_pattern & ~simple_event_user_bits)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_PATTERN);

    const SceUID uid = kernel.get_next_uid();

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {} pattern: {:#b}",
            export_name, uid, thread_id, name, attr, init_pattern);
    }

    const SimpleEventPtr event = std::make_shared<SimpleEvent>(attr);
    event->uid = uid;
    event->pattern = simple_event_with_mark(init_pattern);
    strncpy(event->name, name, KERNELOBJECT_MAX_NAME_LENGTH);
    event->attr = attr;

    event->last_user_data = 0;
    event->auto_reset = (event->attr & SCE_KERNEL_EVENT_ATTR_AUTO_RESET);
    event->cb_wakeup_only = (event->attr & SCE_KERNEL_ATTR_NOTIFY_CB_WAKEUP_ONLY);

    const std::lock_guard<std::mutex> kernel_lock(kernel.mutex);
    kernel.simple_events.emplace(uid, event);

    return uid;
}

SceUID simple_event_find(KernelState &kernel, const char *export_name, const char *pName) {
    if (!pName)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);

    if (strlen(pName) > KERNELOBJECT_MAX_NAME_LENGTH)
        return RET_ERROR(SCE_KERNEL_ERROR_UID_NAME_TOO_LONG);

    if (LOG_SYNC_PRIMITIVES)
        LOG_DEBUG("{}: name: \"{}\"", export_name, pName);

    const std::lock_guard<std::mutex> kernel_lock(kernel.mutex);

    const auto it = std::find_if(kernel.simple_events.begin(), kernel.simple_events.end(), [=](const auto &event) {
        return can_be_opened(event.second->attr) && strncmp(event.second->name, pName, KERNELOBJECT_MAX_NAME_LENGTH) == 0;
    });

    if (it != kernel.simple_events.end())
        return it->first;

    return RET_ERROR(SCE_KERNEL_ERROR_UID_CANNOT_FIND_BY_NAME);
}

SceInt32 simple_event_waitorpoll(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID event_id, SceUInt32 wait_pattern, SceUInt32 *result_pattern, SceUInt64 *user_data, SceUInt32 *timeout, bool is_wait, bool callbacks) {
    const SimpleEventPtr event = find_wait_object(kernel, event_id, kernel.simple_events);
    if (!event) {
        // this may also be a timer event
        return timer_waitorpoll(kernel, export_name, thread_id, event_id, wait_pattern, result_pattern, user_data, timeout, is_wait, callbacks);
    }

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {} existing_pattern: {:#b} wait_pattern: {:#b} timeout: {}"
                  " waiting_threads: {}",
            export_name, event->uid, thread_id, event->name, event->attr, event->pattern, wait_pattern, timeout ? *timeout : 0,
            event->waiters.size());
    }

    const ThreadStatePtr thread = kernel.get_thread(thread_id);
    if (!thread) // the thread is being torn down so fail its last import instead of crashing the process
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);

    WaitContinuationScope continuation(*thread, WaitOperation::event,
        { static_cast<uint32_t>(event_id), wait_pattern, thread->guest_address(result_pattern), thread->guest_address(user_data) }, timeout, callbacks, deadline_from(timeout));
    continuation.record->object = event;
    auto event_lock = continuation.resuming ? std::unique_lock(event->mutex) : event->lock();
    if (!event_lock)
        return SCE_KERNEL_ERROR_UNKNOWN_EVENT_ID;

    if (!continuation.resuming && result_pattern)
        *result_pattern = event->pattern & wait_pattern;

    if (!continuation.resuming && (event->pattern & wait_pattern)) {
        takes_at_once(*event, *thread);
        if (user_data)
            *user_data = event->last_user_data;

        if (event->auto_reset) {
            // all common bits are zeroed, the data goes with them
            event->pattern &= ~wait_pattern;
            event->last_user_data = 0;
        }

        return SCE_KERNEL_OK;
    } else if (is_wait) {
        const Deadline deadline = continuation.deadline();
        const WaitResult r = event->waiters.wait(event_lock, thread, { SCE_KERNEL_WAITTYPE_EVENT, event_id }, { wait_pattern, result_pattern, user_data }, deadline, callbacks);
        writeback_timeout(timeout, deadline);
        const SceInt32 err = guest_result(r);
        if (err < 0) {
            // set it only if a timeout occurs
            // otherwise set in simple_event_setorpulse
            if (user_data)
                *user_data = 0;
            if (result_pattern)
                *result_pattern = event->pattern & wait_pattern;
        }
        return err;
    } else {
        if (user_data)
            *user_data = 0;
        return SCE_KERNEL_ERROR_EVENT_COND;
    }
}

SceInt32 simple_event_setorpulse(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID event_id, SceUInt32 pattern, SceUInt64 user_data, bool is_set) {
    const SimpleEventPtr event = find_sync_object(kernel, event_id, kernel.simple_events);
    if (!event) {
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_EVENT_ID);
    }

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {} existing_pattern: {:#b} set_pattern: {:#b}"
                  " waiting_threads: {}",
            export_name, event->uid, thread_id, event->name, event->attr, event->pattern, pattern,
            event->waiters.size());
    }

    auto event_lock = event->lock();
    if (!event_lock)
        return SCE_KERNEL_ERROR_UNKNOWN_EVENT_ID;

    if (pattern & ~simple_event_user_bits)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_PATTERN);

    const SceUInt32 old_pattern = event->pattern;
    const SceUInt64 old_user_data = event->last_user_data;
    const SceUInt32 new_pattern = event->pattern | simple_event_with_mark(pattern);

    event->pattern = new_pattern;
    event->last_user_data = user_data;
    made_ready(*event);

    event->waiters.wake_if([&](auto &waiter) {
        const SimpleEvent::WaitEntry &wait = waiter.entry;
        if (!(event->pattern & wait.pattern))
            return false;

        if (wait.result_pattern)
            *wait.result_pattern = new_pattern & wait.pattern;

        if (wait.user_data)
            *wait.user_data = event->last_user_data;

        if (event->auto_reset) {
            // all common bits are zeroed, the data goes with them
            event->pattern &= ~wait.pattern;
            event->last_user_data = 0;
        }

        return true;
    });

    if (!is_set) {
        event->pattern = old_pattern;
        event->last_user_data = old_user_data;
    }

    return SCE_KERNEL_OK;
}

SceInt32 simple_event_clear(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID event_id, SceUInt32 clear_pattern) {
    const SimpleEventPtr event = find_sync_object(kernel, event_id, kernel.simple_events);
    if (!event) {
        // this may also be a timer event
        return timer_clear(kernel, export_name, thread_id, event_id, clear_pattern);
    }

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} clear_pattern: {:#b}",
            export_name, event_id, thread_id, clear_pattern);
    }

    auto event_lock = event->lock();
    if (!event_lock)
        return SCE_KERNEL_ERROR_UNKNOWN_EVENT_ID;

    if (clear_pattern & ~simple_event_user_bits)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_PATTERN);

    event->pattern &= clear_pattern;

    return SCE_KERNEL_OK;
}

SceInt32 simple_event_delete(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID event_id) {
    return remove_sync_object(kernel.simple_events, kernel.mutex, event_id) ? SCE_KERNEL_OK : SCE_KERNEL_ERROR_UNKNOWN_SIMPLE_EVENT_ID;
}

// *********
// * Timer *
// *********

inline uint64_t get_current_time() {
    return guest_clock::now_us();
}

SceUID timer_create(KernelState &kernel, MemState &mem, const char *export_name, const char *name, SceUID thread_id, SceUInt32 attr) {
    if (!name)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);
    if (attr & ~allowed_attr::event)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ATTR);
    if ((strlen(name) > 31) && ((attr & 0x80) == 0x80)) {
        return RET_ERROR(SCE_KERNEL_ERROR_UID_NAME_TOO_LONG);
    }

    const SceUID uid = kernel.get_next_uid();

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {}",
            export_name, uid, thread_id, name, attr);
    }

    const TimerPtr timer = std::make_shared<Timer>(attr);
    timer->uid = uid;
    timer->next_event = std::numeric_limits<uint64_t>::max();
    strncpy(timer->name, name, KERNELOBJECT_MAX_NAME_LENGTH);
    timer->attr = attr;

    const std::lock_guard<std::mutex> kernel_lock(kernel.mutex);
    kernel.timers.emplace(uid, timer);

    return uid;
}

SceUID timer_find(KernelState &kernel, const char *export_name, const char *pName) {
    if (strlen(pName) > KERNELOBJECT_MAX_NAME_LENGTH)
        return RET_ERROR(SCE_KERNEL_ERROR_UID_NAME_TOO_LONG);

    if (LOG_SYNC_PRIMITIVES)
        LOG_DEBUG("{}: name: \"{}\"", export_name, pName);

    const std::lock_guard<std::mutex> kernel_lock(kernel.mutex);

    const auto it = std::find_if(kernel.timers.begin(), kernel.timers.end(), [=](const auto &timer) {
        return can_be_opened(timer.second->attr) && strncmp(timer.second->name, pName, KERNELOBJECT_MAX_NAME_LENGTH) == 0;
    });

    if (it != kernel.timers.end())
        return it->first;

    return RET_ERROR(SCE_KERNEL_ERROR_UID_CANNOT_FIND_BY_NAME);
}

static void timer_schedule_event(TimerPtr &timer) {
    uint64_t curr_time = get_current_time();
    timer->next_event = curr_time + timer->event_interval;

    // the first waiter has to wait for the new event time
    timer->waiters.notify_all();
}

SceInt32 timer_set(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID timer_handle, SceUID type, SceKernelSysClock *interval, SceInt32 repeats) {
    TimerPtr timer = find_sync_object(kernel, timer_handle, kernel.timers);
    if (!timer)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_TIMER_ID);

    if (!interval)
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT);

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {} type: {} interval: {} repeats: {}"
                  " waiting_threads: {}",
            export_name, timer->uid, thread_id, timer->name, timer->attr, type, *interval,
            repeats, timer->waiters.size());
    }

    auto timer_lock = timer->lock();
    if (!timer_lock)
        return SCE_KERNEL_ERROR_UNKNOWN_TIMER_ID;
    timer->is_pulse = type != 0;
    timer->is_repeat = repeats != 0;
    timer->event_interval = *interval;

    if (timer->is_started)
        timer_schedule_event(timer);

    return SCE_KERNEL_OK;
}

// this function is actually only called by simple_event_waitorpoll
// as the only way to wait for a timer is using the event function (a timer is an event)
SceInt32 timer_waitorpoll(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID event_id, SceUInt32 bit_pattern, SceUInt32 *result_pattern, SceUInt64 *user_data, SceUInt32 *timeout, bool is_wait, bool callbacks) {
    TimerPtr timer = find_wait_object(kernel, event_id, kernel.timers);
    if (!timer) {
        // the answers are cleared also when there is no such event (measured, program twin1)
        if (result_pattern)
            *result_pattern = 0;
        if (user_data)
            *user_data = 0;
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_EVENT_ID);
    }

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {} timeout: {}"
                  " waiting_threads: {}",
            export_name, timer->uid, thread_id, timer->name, timer->attr, timeout ? *timeout : 0,
            timer->waiters.size());
    }

    const ThreadStatePtr thread = kernel.get_thread(thread_id);
    if (!thread) // the thread is being torn down so fail its last import instead of crashing the process
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);

    WaitContinuationScope continuation(*thread, WaitOperation::timer,
        { static_cast<uint32_t>(event_id), bit_pattern, thread->guest_address(result_pattern), thread->guest_address(user_data) }, timeout, callbacks, deadline_from(timeout));
    continuation.record->object = timer;
    auto lock = continuation.resuming ? std::unique_lock(timer->mutex) : timer->lock();
    if (!lock)
        return SCE_KERNEL_ERROR_UNKNOWN_EVENT_ID;

    if (!continuation.resuming && result_pattern)
        *result_pattern = SCE_KERNEL_EVENT_TIMER;
    if (!continuation.resuming && user_data)
        *user_data = 0;

    uint64_t current_time = get_current_time();
    auto set_next_event = [&]() {
        if (timer->is_repeat) {
            // the event repeats every timer->event_interval, go to the next one after current_time
            timer->next_event += ((current_time - timer->next_event - 1) / timer->event_interval + 1) * timer->event_interval;
        } else {
            timer->next_event = std::numeric_limits<uint64_t>::max();
        }
    };

    if (!continuation.resuming && timer->next_event < current_time) {
        if (!timer->is_pulse) {
            // we can reach pulse event only by waiting
            timer->event_set = true;
        }

        set_next_event();
    }

    if (!continuation.resuming && timer->event_set) {
        if (timer->attr & SCE_KERNEL_EVENT_ATTR_AUTO_RESET) {
            timer->event_set = false;
        }

        return SCE_KERNEL_OK;
    } else if (is_wait) {
        auto restored = thread->take_restored_waiter<WaitQueue<std::monostate>::Waiter>({ SCE_KERNEL_WAITTYPE_EVENT, event_id });
        WaitQueue<std::monostate>::Waiter local{ .thread = thread, .priority = thread->priority };
        auto &waiter = restored ? *restored : local;
        if (!restored) {
            waiter.continuation = continuation.record;
            timer->waiters.push(waiter);
        }

        const Deadline timeout_deadline = continuation.deadline(), expiry = expiry_of(timeout_deadline);
        while (true) {
            if (waiter.result)
                return *waiter.result;
            // only the first waiter waits for the event, the others wait until they are first
            const bool is_first = timer->waiters.front() == &waiter;
            Deadline deadline = expiry;
            if (is_first && timer->next_event != std::numeric_limits<uint64_t>::max()) {
                const uint64_t wait_time = timer->next_event > current_time ? timer->next_event - current_time : 0;
                deadline = std::min(deadline, Deadline(std::chrono::steady_clock::now() + std::chrono::microseconds(wait_time)));
            }

            lock.unlock();
            const WaitResult r = thread->wait({ SCE_KERNEL_WAITTYPE_EVENT, event_id }, deadline, callbacks);
            lock.lock();
            if (!r) {
                timer->waiters.remove(waiter);
                timer->waiters.notify_all();
                return guest_result(r);
            }

            current_time = get_current_time();
            if (timer->waiters.front() == &waiter && (timer->event_set || current_time > timer->next_event))
                break;

            if (!waiter.result && std::chrono::steady_clock::now() >= expiry) {
                timer->waiters.remove(waiter);
                // another waiter may be the first now
                timer->waiters.notify_all();
                writeback_timeout(timeout, timeout_deadline);
                return SCE_KERNEL_ERROR_WAIT_TIMEOUT;
            }
        }

        writeback_timeout(timeout, timeout_deadline);
        timer->waiters.remove(waiter);

        timer->event_set = !timer->is_pulse && !(timer->attr & SCE_KERNEL_EVENT_ATTR_AUTO_RESET);
        set_next_event();
        // notify the other waiting threads
        timer->waiters.notify_all();

        return SCE_KERNEL_OK;
    } else {
        return SCE_KERNEL_ERROR_EVENT_COND;
    }
}

// this function is actually only called by simple_event_clear
SceInt32 timer_clear(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID event_id, SceUInt32 clear_pattern) {
    TimerPtr timer = find_sync_object(kernel, event_id, kernel.timers);
    if (!timer) {
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_EVENT_ID);
    }

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {}",
            export_name, event_id, thread_id);
    }

    auto guard = timer->lock();
    if (!guard)
        return SCE_KERNEL_ERROR_UNKNOWN_EVENT_ID;
    timer->event_set = false;
    return SCE_KERNEL_OK;
}

SceInt32 timer_start(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID timer_handle) {
    TimerPtr timer = find_sync_object(kernel, timer_handle, kernel.timers);
    if (!timer)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_TIMER_ID);

    auto guard = timer->lock();
    if (!guard)
        return SCE_KERNEL_ERROR_UNKNOWN_TIMER_ID;
    if (timer->is_started)
        return 1;
    timer->is_started = true;
    timer->reset_time_base(get_current_time());

    if (timer->event_interval != 0)
        timer_schedule_event(timer);

    return SCE_KERNEL_OK;
}

SceInt32 timer_stop(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID timer_handle) {
    const TimerPtr timer = find_sync_object(kernel, timer_handle, kernel.timers);
    if (!timer)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_TIMER_ID);

    auto timer_lock = timer->lock();
    if (!timer_lock)
        return SCE_KERNEL_ERROR_UNKNOWN_TIMER_ID;
    bool was_stopped = !timer->is_started;
    timer->is_started = false;
    timer->reset_time_base(get_current_time());
    timer->next_event = std::numeric_limits<uint64_t>::max();

    return static_cast<int>(was_stopped);
}

// *********
// * Mutex *
// *********

SceUInt mutex_attr_of_firmware(const SceUInt attr) {
    return attr & allowed_attr::mutex;
}

SceUID mutex_create(KernelState &kernel, MemState &mem, const char *export_name, const char *mutex_name, SceUID thread_id, SceUInt attr, int init_count, Ptr<SceKernelLwMutexWork> workarea, SyncWeight weight) {
    if (!mutex_name)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);
    if (attr & ~(weight == SyncWeight::Light ? allowed_attr::lw_mutex : allowed_attr::mutex))
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ATTR);
    if ((strlen(mutex_name) > 31) && ((attr & 0x80) == 0x80)) {
        return RET_ERROR(SCE_KERNEL_ERROR_UID_NAME_TOO_LONG);
    }
    if (init_count < 0) {
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_COUNT);
    }
    if (init_count > 1 && !(attr & SCE_KERNEL_MUTEX_ATTR_RECURSIVE)) {
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_COUNT);
    }

    if (weight == SyncWeight::Light && !workarea)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);

    const MutexPtr mutex = std::make_shared<Mutex>(attr);
    const SceUID uid = kernel.get_next_uid();
    mutex->uid = uid;
    mutex->init_count = init_count;
    mutex->lock_count = init_count;
    mutex->workarea = workarea;
    strncpy(mutex->name, mutex_name, KERNELOBJECT_MAX_NAME_LENGTH);
    mutex->attr = attr;
    if (init_count > 0) {
        const ThreadStatePtr thread = kernel.get_thread(thread_id);
        if (!thread) // the thread is being torn down so fail its last import instead of crashing the process
            return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);
        mutex->owner = thread->id;
    }
    if (weight == SyncWeight::Light) {
        SceKernelLwMutexWork *workarea_mem = workarea.get(mem);
        workarea_mem->lockCount = init_count;
        if (workarea_mem->lockCount)
            workarea_mem->owner = thread_id;
        workarea_mem->attr = attr;
        workarea_mem->uid = uid;
    }

    const std::lock_guard<std::mutex> kernel_lock(kernel.mutex);
    auto &mutexes = get_mutexes(kernel, weight);
    mutexes.emplace(uid, mutex);

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {} init_count: {}",
            export_name, uid, thread_id, mutex_name, attr, init_count);
    }

    return uid;
}

SceUID mutex_find(KernelState &kernel, const char *export_name, const char *pName) {
    if (strlen(pName) > KERNELOBJECT_MAX_NAME_LENGTH)
        return RET_ERROR(SCE_KERNEL_ERROR_UID_NAME_TOO_LONG);

    if (LOG_SYNC_PRIMITIVES)
        LOG_DEBUG("{}: name: \"{}\"", export_name, pName);

    const std::lock_guard<std::mutex> kernel_lock(kernel.mutex);

    const auto it = std::find_if(kernel.mutexes.begin(), kernel.mutexes.end(), [=](const auto &mutex) {
        return can_be_opened(mutex.second->attr) && strncmp(mutex.second->name, pName, KERNELOBJECT_MAX_NAME_LENGTH) == 0;
    });

    if (it != kernel.mutexes.end())
        return it->first;

    return RET_ERROR(SCE_KERNEL_ERROR_UID_CANNOT_FIND_BY_NAME);
}

inline static int mutex_lock_impl(KernelState &kernel, MemState &mem, const char *export_name, SceUID thread_id, int lock_count, MutexPtr &mutex, SyncWeight weight, SceUInt *timeout, bool only_try, WaitTarget target, bool callbacks, const ThreadStatePtr &caller = nullptr) {
    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {} lock_count: {} timeout: {} waiting_threads: {}",
            export_name, mutex->uid, thread_id, mutex->name, mutex->attr, mutex->lock_count, timeout ? *timeout : 0,
            mutex->waiters.size());
    }

    const ThreadStatePtr thread = caller ? caller : kernel.get_thread(thread_id);
    if (!thread) // the thread is being torn down so fail its last import instead of crashing the process
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);

    // Everything the call can finish without waiting. Runs under the lock of the mutex.
    const auto finish_now = [&]() -> std::optional<int> {
        const bool is_recursive = (mutex->attr & SCE_KERNEL_MUTEX_ATTR_RECURSIVE);
        if (lock_count <= 0 || (!is_recursive && lock_count > 1))
            return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_COUNT);
        if (mutex->owner == thread->id && is_recursive && lock_count > std::numeric_limits<int>::max() - mutex->lock_count)
            return RET_ERROR(weight == SyncWeight::Light ? SCE_KERNEL_ERROR_LW_MUTEX_LOCK_OVF : SCE_KERNEL_ERROR_MUTEX_LOCK_OVF);

        // Not owned: take ownership
        if (mutex->lock_count <= 0) {
            mutex->lock_count += lock_count;
            mutex->owner = thread->id;
            if (weight == SyncWeight::Light) {
                mutex->workarea.get(mem)->lockCount = mutex->lock_count;
                mutex->workarea.get(mem)->owner = thread_id;
            }
            return SCE_KERNEL_OK;
        }

        // Owned by ourselves
        if (mutex->owner == thread->id) {
            if (is_recursive) {
                mutex->lock_count += lock_count;
                if (weight == SyncWeight::Light)
                    mutex->workarea.get(mem)->lockCount += lock_count;

                return SCE_KERNEL_OK;
            }
            if (weight == SyncWeight::Light)
                return RET_ERROR(SCE_KERNEL_ERROR_LW_MUTEX_RECURSIVE);

            return RET_ERROR(SCE_KERNEL_ERROR_MUTEX_RECURSIVE);
        }

        // Owned by someone else: don't sleep if only_try is set
        if (only_try) {
            if (weight == SyncWeight::Light)
                return RET_ERROR(SCE_KERNEL_ERROR_LW_MUTEX_FAILED_TO_OWN);

            return RET_ERROR(SCE_KERNEL_ERROR_MUTEX_FAILED_TO_OWN);
        }
        return std::nullopt;
    };

    const bool condition_phase = target.type == SCE_KERNEL_WAITTYPE_COND_MUTEX || target.type == SCE_KERNEL_WAITTYPE_LW_COND_LW_MUTEX;
    if (!condition_phase && !thread->may_continue_restored_wait()) {
        const auto mutex_lock = mutex->lock();
        if (!mutex_lock)
            return unknown_mutex_id(export_name, weight);
        if (const auto result = finish_now())
            return *result;
    }

    // The call has to wait: from here on it can be captured in a save state.
    const auto outer = thread->current_wait_continuation();
    std::unique_ptr<WaitContinuationScope> own_continuation;
    if (!condition_phase)
        own_continuation = std::make_unique<WaitContinuationScope>(*thread,
            weight == SyncWeight::Light ? WaitOperation::lw_mutex : WaitOperation::mutex,
            std::array<uint32_t, 8>{ static_cast<uint32_t>(mutex->uid), static_cast<uint32_t>(lock_count) }, timeout, callbacks, deadline_from(timeout));
    const auto record = condition_phase ? outer : own_continuation->record;
    if (record && !condition_phase)
        record->object = mutex;
    const bool resumed_queue = record && record->resuming && record->restored_node;
    auto mutex_lock = resumed_queue ? std::unique_lock(mutex->mutex) : mutex->lock();
    if (!mutex_lock)
        return unknown_mutex_id(export_name, weight);

    if (!resumed_queue) {
        if (const auto result = finish_now())
            return *result;
    }

    // Sleep thread!
    const Deadline deadline = condition_phase ? Deadline::max() : own_continuation->deadline();
    const WaitResult r = mutex->waiters.wait(mutex_lock, thread, target, { lock_count }, deadline, callbacks);
    writeback_timeout(timeout, deadline);

    // A deleted mutex has no owner and its work area may already be freed.
    if (weight == SyncWeight::Light && mutex->owner == thread->id) {
        mutex->workarea.get(mem)->lockCount = mutex->lock_count;
        mutex->workarea.get(mem)->owner = thread_id;
    }

    return guest_result(r);
}

int mutex_lock(KernelState &kernel, MemState &mem, const char *export_name, SceUID thread_id, SceUID mutexid, int lock_count, unsigned int *timeout, SyncWeight weight, bool callbacks) {
    assert(mutexid >= 0);

    MutexPtr mutex = find_mutex(kernel, mutexid, weight);
    if (!mutex)
        return unknown_mutex_id(export_name, weight);

    return mutex_lock_impl(kernel, mem, export_name, thread_id, lock_count, mutex, weight, timeout, false, { weight == SyncWeight::Light ? SCE_KERNEL_WAITTYPE_LW_MUTEX : SCE_KERNEL_WAITTYPE_MUTEX, mutexid }, callbacks);
}

int mutex_try_lock(KernelState &kernel, MemState &mem, const char *export_name, SceUID thread_id, SceUID mutexid, int lock_count, SyncWeight weight) {
    assert(mutexid >= 0);

    MutexPtr mutex = find_mutex(kernel, mutexid, weight);
    if (!mutex)
        return unknown_mutex_id(export_name, weight);

    // Never waits, so it has no wait target
    return mutex_lock_impl(kernel, mem, export_name, thread_id, lock_count, mutex, weight, nullptr, true, {}, false);
}

// Nobody owns it any more: the first in the line gets it. Under the lock of the mutex.
static void mutex_pass_on(Mutex &mutex) {
    mutex.lock_count = 0;
    mutex.owner = 0;
    if (auto *waiter = mutex.waiters.front()) {
        mutex.lock_count = waiter->entry.lock_count;
        mutex.owner = waiter->thread->id;
        mutex.waiters.wake(*waiter);
    }
}

// The console gives the mutexes of a thread back when it ends, not the light ones.
void mutexes_of_ended_thread(KernelState &kernel, SceUID thread_id) {
    std::vector<MutexPtr> held;
    {
        const std::lock_guard<std::mutex> kernel_lock(kernel.mutex);
        for (const auto &[uid, mutex] : kernel.mutexes) {
            if (mutex->owner == thread_id)
                held.push_back(mutex);
        }
    }
    for (const auto &mutex : held) {
        const auto guard = mutex->lock();
        if (guard && mutex->owner == thread_id)
            mutex_pass_on(*mutex);
    }
}

inline static int mutex_unlock_impl(KernelState &kernel, MemState &mem, const char *export_name, SceUID thread_id, int unlock_count, MutexPtr &mutex, const ThreadStatePtr &caller = nullptr) {
    const ThreadStatePtr current_thread = caller ? caller : kernel.get_thread(thread_id);
    if (!current_thread) // the thread is being torn down so fail its last import instead of crashing the process
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);

    auto mutex_lock = mutex->lock();
    if (!mutex_lock)
        return unknown_mutex_id(export_name, mutex->workarea ? SyncWeight::Light : SyncWeight::Heavy);

    if (unlock_count <= 0 || (!(mutex->attr & SCE_KERNEL_MUTEX_ATTR_RECURSIVE) && unlock_count > 1))
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_COUNT);
    if (current_thread->id != mutex->owner)
        return RET_ERROR(mutex->workarea ? SCE_KERNEL_ERROR_LW_MUTEX_NOT_OWNED : SCE_KERNEL_ERROR_MUTEX_NOT_OWNED);

    if (current_thread->id == mutex->owner) {
        if (unlock_count > mutex->lock_count) {
            return RET_ERROR(mutex->workarea ? SCE_KERNEL_ERROR_LW_MUTEX_UNLOCK_UDF : SCE_KERNEL_ERROR_MUTEX_UNLOCK_UDF);
        }

        mutex->lock_count -= unlock_count;

        if (mutex->lock_count == 0)
            mutex_pass_on(*mutex);

        // keep the lwmutex workarea in sync
        if (mutex->workarea) {
            SceKernelLwMutexWork *workarea_mem = mutex->workarea.get(mem);
            workarea_mem->lockCount = mutex->lock_count;
            workarea_mem->owner = mutex->owner;
        }
    }

    return SCE_KERNEL_OK;
}

int mutex_unlock(KernelState &kernel, MemState &mem, const char *export_name, SceUID thread_id, SceUID mutexid, int unlock_count, SyncWeight weight) {
    assert(mutexid >= 0);

    MutexPtr mutex = find_mutex(kernel, mutexid, weight);
    if (!mutex)
        return unknown_mutex_id(export_name, weight);

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {} lock_count: {} waiting_threads: {}",
            export_name, mutexid, thread_id, mutex->name, mutex->attr, mutex->lock_count, unlock_count,
            mutex->waiters.size());
    }

    return mutex_unlock_impl(kernel, mem, export_name, thread_id, unlock_count, mutex);
}

// Most locks are free when they are taken and nobody waits when they are given back
bool mutex_lock_at_once(KernelState &kernel, MemState &mem, ThreadState &thread, SceUID mutexid, int lock_count, SyncWeight weight) {
    if (LOG_SYNC_PRIMITIVES || thread.may_continue_restored_wait())
        return false;
    Mutex *const mutex = recent_object(kernel, thread, mutexid, get_mutexes(kernel, weight));
    if (!mutex)
        return false;
    const auto guard = mutex->lock();
    const bool is_recursive = mutex->attr & SCE_KERNEL_MUTEX_ATTR_RECURSIVE;
    if (!guard || lock_count <= 0 || (!is_recursive && lock_count > 1))
        return false;

    if (mutex->lock_count <= 0) {
        mutex->owner = thread.id;
        mutex->lock_count += lock_count;
        if (weight == SyncWeight::Light) {
            mutex->workarea.get(mem)->lockCount = mutex->lock_count;
            mutex->workarea.get(mem)->owner = thread.id;
        }
        return true;
    }
    if (mutex->owner != thread.id || !is_recursive || lock_count > std::numeric_limits<int>::max() - mutex->lock_count)
        return false;
    mutex->lock_count += lock_count;
    if (weight == SyncWeight::Light)
        mutex->workarea.get(mem)->lockCount += lock_count;
    return true;
}

bool mutex_unlock_at_once(KernelState &kernel, MemState &mem, ThreadState &thread, SceUID mutexid, int unlock_count, SyncWeight weight) {
    if (LOG_SYNC_PRIMITIVES || thread.may_continue_restored_wait())
        return false;
    Mutex *const mutex = recent_object(kernel, thread, mutexid, get_mutexes(kernel, weight));
    if (!mutex)
        return false;
    const auto guard = mutex->lock();
    if (!guard || unlock_count <= 0 || (!(mutex->attr & SCE_KERNEL_MUTEX_ATTR_RECURSIVE) && unlock_count > 1)
        || mutex->owner != thread.id || unlock_count > mutex->lock_count
        || (unlock_count == mutex->lock_count && mutex->waiters.front()))
        return false;

    mutex->lock_count -= unlock_count;
    if (mutex->lock_count == 0)
        mutex->owner = 0;
    if (mutex->workarea) {
        mutex->workarea.get(mem)->lockCount = mutex->lock_count;
        mutex->workarea.get(mem)->owner = mutex->owner;
    }
    return true;
}

int mutex_delete(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID mutexid, SyncWeight weight) {
    return remove_sync_object(get_mutexes(kernel, weight), kernel.mutex, mutexid) ? SCE_KERNEL_OK : unknown_mutex_id(export_name, weight);
}

MutexPtr mutex_get(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID mutexid, SyncWeight weight) {
    assert(mutexid >= 0);

    MutexPtr mutex = find_mutex(kernel, mutexid, weight);
    if (!mutex)
        return nullptr;

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {} lock_count: {} waiting_threads: {}",
            export_name, mutexid, thread_id, mutex->name, mutex->attr, mutex->lock_count,
            mutex->waiters.size());
    }
    return mutex;
}

// **************
// * RWLock *
// **************

SceUID rwlock_create(KernelState &kernel, MemState &mem, const char *export_name, const char *name, SceUID thread_id, SceUInt32 attr) {
    if (!name)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);
    if (attr & ~allowed_attr::rwlock)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ATTR);
    if ((strlen(name) > 31) && ((attr & 0x80) == 0x80)) {
        return RET_ERROR(SCE_KERNEL_ERROR_UID_NAME_TOO_LONG);
    }

    const RWLockPtr rwlock = std::make_shared<RWLock>(attr);
    const SceUID uid = kernel.get_next_uid();
    rwlock->uid = uid;
    strncpy(rwlock->name, name, KERNELOBJECT_MAX_NAME_LENGTH);
    rwlock->attr = attr;

    const std::lock_guard<std::mutex> kernel_lock(kernel.mutex);
    kernel.rwlocks.emplace(uid, rwlock);

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {}",
            export_name, uid, thread_id, name, attr);
    }

    return uid;
}

// Hands the lock to queued waiters, in queue order, as far as the rules allow (RWLockCore::grant_queued).
// Must run after every change that can free the lock or drop a queued writer. rwlock->mutex held.
static void rwlock_wake_waiters(RWLock &rwlock) {
    RWLockCore<SceUID>::Pass pass;
    rwlock.waiters.wake_if([&](auto &waiter) {
        return rwlock.serve(pass, waiter.thread->id, waiter.entry.is_write);
    });
}

// The write of a thread that ends is given back, its reads stay counted
void rwlocks_of_ended_thread(KernelState &kernel, SceUID thread_id) {
    std::vector<RWLockPtr> locks;
    {
        const std::lock_guard<std::mutex> kernel_lock(kernel.mutex);
        for (const auto &[uid, rwlock] : kernel.rwlocks)
            locks.push_back(rwlock);
    }
    for (const auto &rwlock : locks) {
        const auto guard = rwlock->lock();
        if (!guard || rwlock->writes == 0 || rwlock->writer != thread_id)
            continue;
        rwlock->reset();
        rwlock_wake_waiters(*rwlock);
    }
}

static SceInt32 rwlock_error(RWLockAnswer answer) {
    switch (answer) {
    case RWLockAnswer::Done:
        return SCE_KERNEL_OK;
    case RWLockAnswer::WriteAgain:
        return SCE_KERNEL_ERROR_RW_LOCK_RECURSIVE;
    case RWLockAnswer::Wait:
    case RWLockAnswer::ReadInWrite:
        return SCE_KERNEL_ERROR_RW_LOCK_FAILED_TO_LOCK;
    case RWLockAnswer::ReadBackInWrite:
        return SCE_KERNEL_ERROR_RW_LOCK_FAILED_TO_UNLOCK;
    case RWLockAnswer::NoReader:
        return SCE_KERNEL_ERROR_RW_LOCK_UNLOCK_UDF;
    case RWLockAnswer::NotTheWriter:
        break;
    }
    return SCE_KERNEL_ERROR_RW_LOCK_NOT_OWNED;
}

static bool rwlock_recursive_attr(const RWLock &rwlock) {
    return (rwlock.attr & SCE_KERNEL_MUTEX_ATTR_RECURSIVE) != 0; // SCE_KERNEL_RW_LOCK_ATTR_RECURSIVE
}

SceInt32 rwlock_lock(KernelState &kernel, MemState &mem, const char *export_name, SceUID thread_id, SceUID lock_id, uint32_t *timeout, bool is_write, bool callbacks) {
    const ThreadStatePtr thread = kernel.get_thread(thread_id);
    if (!thread) // the thread is being torn down so fail its last import instead of crashing the process
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);
    const RWLockPtr rwlock = find_wait_object(kernel, lock_id, kernel.rwlocks);

    if (!rwlock)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_RW_LOCK_ID);

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {} timeout: {} waiting_threads: {}",
            export_name, lock_id, thread_id, rwlock->name, rwlock->attr, timeout ? *timeout : 0,
            rwlock->waiters.size());
    }

    WaitContinuationScope continuation(*thread, is_write ? WaitOperation::rw_write : WaitOperation::rw_read,
        { static_cast<uint32_t>(lock_id) }, timeout, callbacks, deadline_from(timeout));
    continuation.record->object = rwlock;
    auto rwlock_lock = continuation.resuming ? std::unique_lock(rwlock->mutex) : rwlock->lock();
    if (!rwlock_lock)
        return SCE_KERNEL_ERROR_UNKNOWN_RW_LOCK_ID;

    if (!continuation.resuming) {
        const RWLockAnswer answer = rwlock->lock_as(thread->id, is_write, rwlock_recursive_attr(*rwlock), rwlock->writer_queued());
        if (answer != RWLockAnswer::Wait)
            return rwlock_error(answer);
    }

    // Wait until a waker hands the lock over (rwlock_wake_waiters records the hold before waking)
    const Deadline deadline = continuation.deadline();
    const WaitResult r = rwlock->waiters.wait(rwlock_lock, thread, { SCE_KERNEL_WAITTYPE_RW_LOCK, lock_id }, { is_write }, deadline, callbacks);
    writeback_timeout(timeout, deadline);
    if (r && *r != SCE_KERNEL_OK && is_write && !rwlock->deleted.load(std::memory_order_relaxed)) {
        // A writer that gave up (timeout / cancel) no longer holds back the readers queued behind it
        rwlock_wake_waiters(*rwlock);
    }
    return guest_result(r);
}

// Non-blocking variant of rwlock_lock: same acquisition rules, but when the caller would have to
// wait it fails with SCE_KERNEL_ERROR_RW_LOCK_FAILED_TO_LOCK instead.
SceInt32 rwlock_try_lock(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID lock_id, bool is_write) {
    const ThreadStatePtr thread = kernel.get_thread(thread_id);
    if (!thread) // the thread is being torn down so fail its last import instead of crashing the process
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);
    const RWLockPtr rwlock = find_wait_object(kernel, lock_id, kernel.rwlocks);

    if (!rwlock)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_RW_LOCK_ID);

    auto rwlock_lock = rwlock->lock();
    if (!rwlock_lock)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_RW_LOCK_ID);

    return rwlock_error(rwlock->lock_as(thread->id, is_write, rwlock_recursive_attr(*rwlock), rwlock->writer_queued()));
}

SceInt32 rwlock_unlock(KernelState &kernel, MemState &mem, const char *export_name, SceUID thread_id, SceUID lock_id, bool is_write) {
    const ThreadStatePtr current_thread = kernel.get_thread(thread_id);
    if (!current_thread) // the thread is being torn down so fail its last import instead of crashing the process
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);
    const RWLockPtr rwlock = find_sync_object(kernel, lock_id, kernel.rwlocks);

    if (!rwlock)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_RW_LOCK_ID);

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {} waiting_threads: {}",
            export_name, lock_id, thread_id, rwlock->name, rwlock->attr,
            rwlock->waiters.size());
    }

    auto rwlock_lock = rwlock->lock();
    if (!rwlock_lock)
        return SCE_KERNEL_ERROR_UNKNOWN_RW_LOCK_ID;

    if (const RWLockAnswer answer = rwlock->unlock_as(current_thread->id, is_write); answer != RWLockAnswer::Done)
        return rwlock_error(answer);

    rwlock_wake_waiters(*rwlock);
    return SCE_KERNEL_OK;
}

SceInt32 rwlock_delete(KernelState &kernel, MemState &mem, const char *export_name, SceUID thread_id, SceUID lock_id) {
    return remove_sync_object(kernel.rwlocks, kernel.mutex, lock_id) ? SCE_KERNEL_OK : SCE_KERNEL_ERROR_UNKNOWN_RW_LOCK_ID;
}

// **************
// * Semaphore *
// **************

SceUID semaphore_create(KernelState &kernel, const char *export_name, const char *name, SceUID thread_id, SceUInt attr, int init_val, int max_val, const bool highest_may_be_0) {
    if (!name)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);
    if (attr & ~allowed_attr::semaphore)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ATTR);
    if ((strlen(name) > 31) && ((attr & 0x80) == 0x80)) {
        return RET_ERROR(SCE_KERNEL_ERROR_UID_NAME_TOO_LONG);
    }

    if (init_val < 0 || max_val < (highest_may_be_0 ? 0 : 1) || init_val > max_val)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_COUNT);

    const SemaphorePtr semaphore = std::make_shared<Semaphore>(attr);
    const SceUID uid = kernel.get_next_uid();
    semaphore->uid = uid;
    semaphore->init_val = init_val;
    semaphore->val = init_val;
    semaphore->max = max_val;
    semaphore->attr = attr;
    strncpy(semaphore->name, name, KERNELOBJECT_MAX_NAME_LENGTH);

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {} init_val: {} max_val: {}",
            export_name, uid, thread_id, name, attr, init_val, max_val);
    }

    const std::lock_guard<std::mutex> kernel_lock(kernel.mutex);
    kernel.semaphores.emplace(uid, semaphore);

    return uid;
}

SceUID semaphore_find(KernelState &kernel, const char *export_name, const char *pName) {
    if (strlen(pName) > KERNELOBJECT_MAX_NAME_LENGTH)
        return RET_ERROR(SCE_KERNEL_ERROR_UID_NAME_TOO_LONG);

    if (LOG_SYNC_PRIMITIVES)
        LOG_DEBUG("{}: name: \"{}\"", export_name, pName);

    const std::lock_guard<std::mutex> kernel_lock(kernel.mutex);

    const auto it = std::find_if(kernel.semaphores.begin(), kernel.semaphores.end(), [=](const auto &sema) {
        return can_be_opened(sema.second->attr) && strncmp(sema.second->name, pName, KERNELOBJECT_MAX_NAME_LENGTH) == 0;
    });

    if (it != kernel.semaphores.end())
        return it->first;

    return RET_ERROR(SCE_KERNEL_ERROR_UID_CANNOT_FIND_BY_NAME);
}

// Gives the count to the waiting threads in their order, up to the first one it is not enough for. Under its lock.
static void semaphore_serve(Semaphore &semaphore) {
    while (auto *waiter = semaphore.waiters.front()) {
        if (semaphore.val < waiter->entry.need_count)
            break;
        semaphore.val -= waiter->entry.need_count;
        semaphore.waiters.wake(*waiter);
    }
}

SceInt32 semaphore_wait(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID semaId, SceInt32 needCount, SceUInt32 *pTimeout, bool callbacks) {
    assert(semaId >= 0);

    const SemaphorePtr semaphore = find_wait_object(kernel, semaId, kernel.semaphores);
    if (!semaphore) {
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_SEMA_ID);
    }

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {} val: {} timeout: {} waiting_threads: {}",
            export_name, semaphore->uid, thread_id, semaphore->name, semaphore->attr, semaphore->val,
            pTimeout ? *pTimeout : 0, semaphore->waiters.size());
    }

    const ThreadStatePtr thread = kernel.get_thread(thread_id);
    if (!thread) // the thread is being torn down so fail its last import instead of crashing the process
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);

    if (!thread->may_continue_restored_wait()) {
        const auto semaphore_lock = semaphore->lock();
        if (!semaphore_lock)
            return SCE_KERNEL_ERROR_UNKNOWN_SEMA_ID;
        if (needCount <= 0 || needCount > semaphore->max)
            return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_COUNT);
        if (semaphore->can_take(needCount, thread->priority)) {
            semaphore->val -= needCount;
            takes_at_once(*semaphore, *thread);
            return SCE_KERNEL_OK;
        }
    }

    // The call has to wait: from here on it can be captured in a save state.
    WaitContinuationScope continuation(*thread, WaitOperation::semaphore,
        { static_cast<uint32_t>(semaId), static_cast<uint32_t>(needCount) }, pTimeout, callbacks, deadline_from(pTimeout));
    continuation.record->object = semaphore;
    auto semaphore_lock = continuation.resuming ? std::unique_lock(semaphore->mutex) : semaphore->lock();
    if (!semaphore_lock)
        return SCE_KERNEL_ERROR_UNKNOWN_SEMA_ID;

    if (continuation.resuming || !semaphore->can_take(needCount, thread->priority)) {
        const Deadline deadline = continuation.deadline();
        const WaitResult r = semaphore->waiters.wait(semaphore_lock, thread, { SCE_KERNEL_WAITTYPE_SEMAPHORE, semaId }, { needCount }, deadline, callbacks);
        writeback_timeout(pTimeout, deadline);
        // The first in the line gave up: there may be enough for the next one (measured, program twin8).
        if ((!r || *r != SCE_KERNEL_OK) && !semaphore->deleted.load(std::memory_order_relaxed))
            semaphore_serve(*semaphore);
        return guest_result(r);
    } else {
        semaphore->val -= needCount;
        takes_at_once(*semaphore, *thread);
    }

    return SCE_KERNEL_OK;
}

int semaphore_signal(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID semaid, int signal, bool takes_negative) {
    assert(semaid >= 0);

    const SemaphorePtr semaphore = find_sync_object(kernel, semaid, kernel.semaphores);
    if (!semaphore) {
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_SEMA_ID);
    }

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {} val: {} signal: {} waiting_threads: {}",
            export_name, semaphore->uid, thread_id, semaphore->name, semaphore->attr, semaphore->val, signal,
            semaphore->waiters.size());
    }

    auto semaphore_lock = semaphore->lock();
    if (!semaphore_lock)
        return SCE_KERNEL_ERROR_UNKNOWN_SEMA_ID;

    if (signal < 0 && !takes_negative)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_COUNT);
    if (static_cast<int64_t>(semaphore->val) + signal > semaphore->max) {
        return RET_ERROR(SCE_KERNEL_ERROR_SEMA_OVF);
    }
    semaphore->val += signal;
    made_ready(*semaphore);

    semaphore_serve(*semaphore);

    return SCE_KERNEL_OK;
}

bool semaphore_wait_at_once(KernelState &kernel, ThreadState &thread, SceUID semaid, int need_count) {
    if (LOG_SYNC_PRIMITIVES || thread.may_continue_restored_wait())
        return false;
    Semaphore *const semaphore = recent_object(kernel, thread, semaid, kernel.semaphores);
    if (!semaphore)
        return false;
    const auto guard = semaphore->lock();
    if (!guard || need_count <= 0 || !semaphore->can_take(need_count, thread.priority))
        return false;
    semaphore->val -= need_count;
    takes_at_once(*semaphore, thread);
    return true;
}

bool semaphore_signal_at_once(KernelState &kernel, ThreadState &thread, SceUID semaid, int signal) {
    if (LOG_SYNC_PRIMITIVES || signal < 0) // what a negative number does depends on the program: the slow way knows
        return false;
    Semaphore *const semaphore = recent_object(kernel, thread, semaid, kernel.semaphores);
    if (!semaphore)
        return false;
    const auto guard = semaphore->lock();
    if (!guard || semaphore->waiters.front() || static_cast<int64_t>(semaphore->val) + signal > semaphore->max)
        return false;
    semaphore->val += signal;
    made_ready(*semaphore);
    return true;
}

int semaphore_delete(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID semaid) {
    return remove_sync_object(kernel.semaphores, kernel.mutex, semaid) ? SCE_KERNEL_OK : SCE_KERNEL_ERROR_UNKNOWN_SEMA_ID;
}

int semaphore_cancel(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID semaid, SceInt32 setCount, SceUInt32 *pNumWaitThreads) {
    assert(semaid >= 0);

    const SemaphorePtr semaphore = find_sync_object(kernel, semaid, kernel.semaphores);
    if (!semaphore) {
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_SEMA_ID);
    }

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {} val: {} waiting_threads: {}",
            export_name, semaphore->uid, thread_id, semaphore->name, semaphore->attr, semaphore->val,
            semaphore->waiters.size());
    }

    auto semaphore_lock = semaphore->lock();
    if (!semaphore_lock)
        return SCE_KERNEL_ERROR_UNKNOWN_SEMA_ID;
    if (setCount > semaphore->max) {
        return SCE_KERNEL_ERROR_ILLEGAL_COUNT;
    }
    const auto nb_threads = static_cast<SceUInt32>(semaphore->waiters.wake_all(SCE_KERNEL_ERROR_WAIT_CANCEL));

    if (setCount < 0) {
        semaphore->val = semaphore->init_val;
    } else {
        semaphore->val = setCount;
    }
    if (pNumWaitThreads)
        *pNumWaitThreads = nb_threads;
    return SCE_KERNEL_OK;
}

// **********************
// * Condition Variable *
// **********************

SceUID condvar_create(KernelState &kernel, MemState &mem, const char *export_name, const char *name, SceUID thread_id, SceUInt attr, SceUID assoc_mutexid, Ptr<SceKernelLwCondWork> workarea, SyncWeight weight) {
    if (!name)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);
    if (attr & ~(weight == SyncWeight::Light ? allowed_attr::lw_cond : allowed_attr::cond))
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ATTR);
    if ((strlen(name) > 31) && ((attr & 0x80) == 0x80)) {
        return RET_ERROR(SCE_KERNEL_ERROR_UID_NAME_TOO_LONG);
    }
    if (weight == SyncWeight::Light && !workarea)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);
    MutexPtr assoc_mutex = find_mutex(kernel, assoc_mutexid, weight);
    if (!assoc_mutex)
        return unknown_mutex_id(export_name, weight);

    const SceUID uid = kernel.get_next_uid();

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {} assoc_mutexid: {}",
            export_name, uid, thread_id, name, attr, assoc_mutexid);
    }

    const CondvarPtr condvar = std::make_shared<Condvar>(attr);
    condvar->uid = uid;
    condvar->attr = attr;
    condvar->associated_mutex = std::move(assoc_mutex);
    condvar->lightweight = weight == SyncWeight::Light;
    strncpy(condvar->name, name, KERNELOBJECT_MAX_NAME_LENGTH);

    if (weight == SyncWeight::Light)
        workarea.get(mem)->uid = uid;

    const std::lock_guard<std::mutex> kernel_lock(kernel.mutex);
    auto &condvars = get_condvars(kernel, weight);
    condvars.emplace(uid, condvar);

    return uid;
}

int condvar_wait(KernelState &kernel, MemState &mem, const char *export_name, SceUID thread_id, SceUID condid, SceUInt *timeout, SyncWeight weight, bool callbacks) {
    const CondvarPtr condvar = find_condvar(kernel, condid, weight);
    if (!condvar)
        return unknown_cond_id(export_name, weight);
    const ThreadStatePtr thread = kernel.get_thread(thread_id);
    if (!thread)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);
    WaitContinuationScope continuation(*thread, weight == SyncWeight::Light ? WaitOperation::lw_cond : WaitOperation::cond,
        { static_cast<uint32_t>(condid), static_cast<uint32_t>(condvar->associated_mutex->uid) }, timeout, callbacks, deadline_from(timeout));
    continuation.record->object = condvar;
    continuation.record->associated_object = condvar->associated_mutex;
    auto condition_variable_lock = continuation.resuming ? std::unique_lock(condvar->mutex) : condvar->lock();
    if (!condition_variable_lock)
        return unknown_cond_id(export_name, weight);
    WaitResult result = SCE_KERNEL_OK;
    const bool reacquiring = continuation.resuming && continuation.record->state.phase == WaitPhase::reacquire_mutex;
    if (!reacquiring) {
        if (!continuation.resuming) {
            if (auto error = mutex_unlock_impl(kernel, mem, export_name, thread_id, 1, condvar->associated_mutex, thread))
                return error;
        }
        const Deadline deadline = continuation.deadline();
        result = condvar->waiters.wait(condition_variable_lock, thread,
            { weight == SyncWeight::Light ? SCE_KERNEL_WAITTYPE_LW_COND_SIGNAL : SCE_KERNEL_WAITTYPE_COND_SIGNAL, condid }, {}, deadline, callbacks);
        writeback_timeout(timeout, deadline);
        if (!result || (*result != SCE_KERNEL_OK && *result != SCE_KERNEL_ERROR_WAIT_TIMEOUT))
            return guest_result(result);
        {
            const std::lock_guard guard(continuation.record->mutex);
            auto &state = continuation.record->state;
            state.phase = WaitPhase::reacquire_mutex;
            state.condition_result = *result;
            state.has_result = false;
            state.sequence = 0;
            state.queued = false;
            continuation.record->deadline = Deadline::max();
        }
    } else {
        result = continuation.record->state.condition_result;
    }
    condition_variable_lock.unlock();
    const int lock_result = mutex_lock_impl(kernel, mem, export_name, thread_id, 1, condvar->associated_mutex, weight, nullptr, false,
        { weight == SyncWeight::Light ? SCE_KERNEL_WAITTYPE_LW_COND_LW_MUTEX : SCE_KERNEL_WAITTYPE_COND_MUTEX, condid }, callbacks, thread);
    if (lock_result == SCE_KERNEL_ERROR_WAIT_DELETE ||
        lock_result == SCE_KERNEL_ERROR_UNKNOWN_MUTEX_ID || lock_result == SCE_KERNEL_ERROR_UNKNOWN_LW_MUTEX_ID)
        return weight == SyncWeight::Light ? SCE_KERNEL_ERROR_WAIT_DELETE_LW_MUTEX : SCE_KERNEL_ERROR_WAIT_DELETE_MUTEX;
    if (lock_result == SCE_KERNEL_ERROR_WAIT_CANCEL)
        return SCE_KERNEL_ERROR_WAIT_CANCEL_MUTEX;
    return *result == SCE_KERNEL_OK ? lock_result : *result;
}

int condvar_signal(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID condid, Condvar::SignalTarget signal_target, SyncWeight weight) {
    assert(condid >= 0);

    const CondvarPtr condvar = find_condvar(kernel, condid, weight);
    if (!condvar)
        return unknown_cond_id(export_name, weight);

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} name: \"{}\" attr: {} assoc_mutexid: {} waiting_threads: {}",
            export_name, condvar->uid, condvar->name, condvar->attr, condvar->associated_mutex->uid,
            condvar->waiters.size());
    }

    const auto target_type = signal_target.type;

    auto condvar_lock = condvar->lock();
    if (!condvar_lock)
        return unknown_cond_id(export_name, weight);

    if (target_type == Condvar::SignalTarget::Type::Specific) {
        // Search for specified waiting thread
        auto *waiter = condvar->waiters.find_if([&](auto &w) { return w.thread->id == signal_target.thread_id; });
        if (waiter) {
            condvar->waiters.wake(*waiter);
        } else {
            LOG_ERROR("[SYNCLOST] {}: SignalCondTo target {} is NOT waiting on cv {}", export_name, signal_target.thread_id, condid);
            return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);
        }
    } else if (target_type == Condvar::SignalTarget::Type::Any) {
        if (auto *waiter = condvar->waiters.front())
            condvar->waiters.wake(*waiter);
    } else {
        condvar->waiters.wake_all();
    }

    return SCE_KERNEL_OK;
}

int condvar_delete(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID condid, SyncWeight weight) {
    return remove_sync_object(get_condvars(kernel, weight), kernel.mutex, condid) ? SCE_KERNEL_OK : unknown_cond_id(export_name, weight);
}

// **************
// * Event Flag *
// **************

SceUID eventflag_clear(KernelState &kernel, const char *export_name, SceUID evfId, SceUInt32 bitPattern) {
    const EventFlagPtr event = find_sync_object(kernel, evfId, kernel.eventflags);
    if (!event) {
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_EVF_ID);
    }

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} bitPattern: {:#b}",
            export_name, evfId, bitPattern);
    }

    auto event_lock = event->lock();
    if (!event_lock)
        return SCE_KERNEL_ERROR_UNKNOWN_EVF_ID;

    event->flags &= bitPattern;

    return SCE_KERNEL_OK;
}

SceUID eventflag_create(KernelState &kernel, const char *export_name, SceUID thread_id, const char *pName, SceUInt32 attr, SceUInt32 initPattern) {
    if (!pName)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);
    if (attr & ~allowed_attr::event_flag)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ATTR);
    if (((attr & 0x80) == 0x80) && (strlen(pName) > KERNELOBJECT_MAX_NAME_LENGTH)) {
        return RET_ERROR(SCE_KERNEL_ERROR_UID_NAME_TOO_LONG);
    }

    const SceUID uid = kernel.get_next_uid();

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {} bitPattern: {:#b}",
            export_name, uid, thread_id, pName, attr, initPattern);
    }

    const EventFlagPtr event = std::make_shared<EventFlag>(attr);
    event->uid = uid;
    event->flags = initPattern;
    event->init_flags = initPattern;
    strncpy(event->name, pName, KERNELOBJECT_MAX_NAME_LENGTH);
    event->attr = attr;
    const std::lock_guard<std::mutex> kernel_lock(kernel.mutex);
    kernel.eventflags.emplace(uid, event);

    return uid;
}

SceUID eventflag_find(KernelState &kernel, const char *export_name, const char *pName) {
    if (strlen(pName) > KERNELOBJECT_MAX_NAME_LENGTH)
        return RET_ERROR(SCE_KERNEL_ERROR_UID_NAME_TOO_LONG);

    if (LOG_SYNC_PRIMITIVES)
        LOG_DEBUG("{}: name: \"{}\"", export_name, pName);

    const std::lock_guard<std::mutex> kernel_lock(kernel.mutex);

    const auto it = std::find_if(kernel.eventflags.begin(), kernel.eventflags.end(), [=](const auto &evf) {
        return can_be_opened(evf.second->attr) && strncmp(evf.second->name, pName, KERNELOBJECT_MAX_NAME_LENGTH) == 0;
    });

    if (it != kernel.eventflags.end())
        return it->first;

    return RET_ERROR(SCE_KERNEL_ERROR_UID_CANNOT_FIND_BY_NAME);
}

// clearing all of the flags and clearing the pattern exclude each other
static bool eventflag_mode_exists(SceUInt32 mode) {
    return !(mode & ~7u) && (mode & (SCE_EVENT_WAITCLEAR | SCE_EVENT_WAITCLEAR_PAT)) != (SCE_EVENT_WAITCLEAR | SCE_EVENT_WAITCLEAR_PAT);
}

static int eventflag_waitorpoll(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID event_id, unsigned int flags, unsigned int wait, unsigned int *outBits, SceUInt *timeout, bool dowait, bool callbacks) {
    assert(event_id >= 0);

    const EventFlagPtr event = find_wait_object(kernel, event_id, kernel.eventflags);
    if (!event) {
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_EVF_ID);
    }

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {} existing_flags: {:#b} wait_flags: {:#b} timeout: {}"
                  " waiting_threads: {}",
            export_name, event->uid, thread_id, event->name, event->attr, event->flags, flags, timeout ? *timeout : 0,
            event->waiters.size());
    }

    const ThreadStatePtr thread = kernel.get_thread(thread_id);
    if (!thread) // the thread is being torn down so fail its last import instead of crashing the process
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);

    // Everything the call can finish without waiting. Runs under the lock of the event flag.
    const auto finish_now = [&]() -> std::optional<int> {
        const auto refuse = [&](SceInt32 error) {
            if (outBits)
                *outBits = 0;
            return RET_ERROR(error);
        };
        if (!flags)
            return refuse(SCE_KERNEL_ERROR_INVALID_ARGUMENT);
        if (!eventflag_mode_exists(wait))
            return refuse(SCE_KERNEL_ERROR_ILLEGAL_MODE);
        if ((event->attr & 0x1000) == 0 && !event->waiters.empty())
            return refuse(SCE_KERNEL_ERROR_EVF_MULTI);

        const bool condition = (wait & SCE_EVENT_WAITOR) ? (event->flags & flags) != 0 : (event->flags & flags) == flags;
        if (outBits) {
            *outBits = event->flags;
        }
        if (!condition)
            return dowait ? std::nullopt : std::optional<int>(SCE_KERNEL_ERROR_EVF_COND);
        takes_at_once(*event, *thread);

        if (wait & SCE_EVENT_WAITCLEAR) {
            event->flags = 0;
        }
        if (wait & SCE_EVENT_WAITCLEAR_PAT) {
            event->flags &= ~flags;
        }
        return SCE_KERNEL_OK;
    };
    if (!thread->may_continue_restored_wait()) {
        const auto event_lock = event->lock();
        if (!event_lock)
            return SCE_KERNEL_ERROR_UNKNOWN_EVF_ID;
        if (const auto result = finish_now())
            return *result;
    }

    // The call has to wait: from here on it can be captured in a save state.
    WaitContinuationScope continuation(*thread, WaitOperation::event_flag,
        { static_cast<uint32_t>(event_id), flags, wait, thread->guest_address(outBits) }, timeout, callbacks, deadline_from(timeout));
    continuation.record->object = event;
    auto event_lock = continuation.resuming ? std::unique_lock(event->mutex) : event->lock();
    if (!event_lock)
        return SCE_KERNEL_ERROR_UNKNOWN_EVF_ID;

    if (!continuation.resuming) {
        if (const auto result = finish_now())
            return *result;
    }

    if (dowait) {
        const Deadline deadline = continuation.deadline();
        const WaitResult r = event->waiters.wait(event_lock, thread, { SCE_KERNEL_WAITTYPE_EVENTFLAG, event_id }, { wait, flags, outBits }, deadline, callbacks);
        writeback_timeout(timeout, deadline);
        const SceInt32 err = guest_result(r);
        if ((err == SCE_KERNEL_ERROR_WAIT_TIMEOUT || err == SCE_KERNEL_ERROR_WAIT_DELETE) && outBits) {
            // set it only if a timeout occurs
            // otherwise set in eventflag_set or eventflag_cancel
            *outBits = event->flags;
        }

        return err;
    } else {
        return SCE_KERNEL_ERROR_EVF_COND;
    }
}

SceInt32 eventflag_wait(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID evfId, SceUInt32 bitPattern, SceUInt32 waitMode, SceUInt32 *pResultPat, SceUInt32 *pTimeout, bool callbacks) {
    return eventflag_waitorpoll(kernel, export_name, thread_id, evfId, bitPattern, waitMode, pResultPat, pTimeout, true, callbacks);
}

int eventflag_poll(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID event_id, unsigned int flags, unsigned int wait, unsigned int *outBits) {
    return eventflag_waitorpoll(kernel, export_name, thread_id, event_id, flags, wait, outBits, 0, false, false);
}

int KernelState::try_break_provable_evf_cycle() {
    struct FlagInfo {
        EventFlagPtr event;
        uint32_t wanted_union = 0;
    };
    std::unordered_map<SceUID, FlagInfo> flags;
    std::unordered_map<SceUID, SceUID> thread_waits_on;
    {
        const std::lock_guard<std::mutex> lock(mutex);
        for (const auto &[uid, event] : eventflags) {
            auto evlock = event->lock();
            if (!evlock || event->waiters.empty())
                continue;
            FlagInfo fi;
            fi.event = event;
            event->waiters.for_each([&](const auto &w) {
                if (!w.thread)
                    return;
                fi.wanted_union |= w.entry.pattern;
                thread_waits_on[w.thread->id] = uid;
            });
            flags.emplace(uid, std::move(fi));
        }
    }
    if (flags.empty())
        return 0;

    const std::unordered_map<SceUID, std::set<SceUID>> setters_snapshot = evf_setters.snapshot();

    int broken = 0;
    for (auto &[uid, fi] : flags) {
        const auto st = setters_snapshot.find(uid);
        if (st == setters_snapshot.end() || st->second.empty())
            continue; // nobody ever set it ?!
        bool all_setters_blocked_here = true;
        for (const SceUID setter : st->second) {
            const auto w = thread_waits_on.find(setter);
            if (w == thread_waits_on.end() || !flags.count(w->second)) {
                all_setters_blocked_here = false;
                break;
            }
        }
        if (!all_setters_blocked_here)
            continue;
        LOG_ERROR("[EVFCYCLE] flag {} '{}' looks PROVABLY dead: every historical setter is itself blocked on a flag with waiters - setting bits 0x{:X}",
            uid, fi.event->name, fi.wanted_union);
        eventflag_set(*this, "provable_cycle_breaker", 0, uid, fi.wanted_union);
        broken++;
    }
    return broken;
}

int KernelState::try_break_frame_sync_deadlock(std::vector<SceUID> &already_nudged) {
    std::vector<std::pair<SceUID, SceUInt32>> nudges;
    {
        const std::lock_guard<std::mutex> lock(mutex);
        // A thread that still runs (a long load, unpacking) sets the flags the others wait for when it is done. Waking the idle
        // workers before that hands them a job that is not there.
        for (const auto &[tid, thread] : threads) {
            if (thread->status == ThreadStatus::running)
                return 0;
        }
        for (auto &[uid, event] : eventflags) {
            if (std::find(already_nudged.begin(), already_nudged.end(), uid) != already_nudged.end())
                continue;
            auto ev_lock = event->lock();
            if (!ev_lock || event->waiters.empty())
                continue;
            bool any_satisfiable = false;
            SceUInt32 need = 0;
            int best_prio = 0x7fffffff;
            event->waiters.for_each([&](const auto &w) {
                const bool cond = (w.entry.wait_mode & SCE_EVENT_WAITOR)
                    ? ((event->flags & w.entry.pattern) != 0)
                    : ((event->flags & w.entry.pattern) == w.entry.pattern);
                if (cond)
                    any_satisfiable = true;
                if (w.priority < best_prio) {
                    best_prio = w.priority;
                    need = w.entry.pattern;
                }
            });
            if (!any_satisfiable && need != 0)
                nudges.emplace_back(uid, need);
        }
    }
    for (const auto &[uid, bits] : nudges) {
        LOG_ERROR("DEADLOCK BREAKER: event flag {} has blocked waiter(s) with no satisfiable condition; setting bits {:#x} to break a frame-sync deadlock (once per flag per stall)", uid, bits);
        already_nudged.push_back(uid);
        eventflag_set(*this, "deadlock_breaker", 0, uid, bits);
    }
    return static_cast<int>(nudges.size());
}

SceInt32 eventflag_set(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID evfId, SceUInt32 bitPattern) {
    assert(evfId >= 0);

    const EventFlagPtr event = find_sync_object(kernel, evfId, kernel.eventflags);
    if (!event) {
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_EVF_ID);
    }

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {} existing_flags: {:#b} set_flags: {:#b}"
                  " waiting_threads: {}",
            export_name, event->uid, thread_id, event->name, event->attr, event->flags, bitPattern,
            event->waiters.size());
    }

    auto event_lock = event->lock();
    if (!event_lock)
        return SCE_KERNEL_ERROR_UNKNOWN_EVF_ID;
    event->flags |= bitPattern;
    made_ready(*event);
    event->waiters.wake_if([&](auto &waiter) {
        const EventFlag::WaitEntry &wait = waiter.entry;
        const SceUInt32 waiting_flags = wait.pattern;

        bool condition;
        if (wait.wait_mode & SCE_EVENT_WAITOR) {
            condition = event->flags & waiting_flags;
        } else {
            condition = (event->flags & waiting_flags) == waiting_flags;
        }

        if (!condition)
            return false;

        if (wait.out_bits) {
            *wait.out_bits = event->flags;
        }

        if (wait.wait_mode & SCE_EVENT_WAITCLEAR) {
            event->flags = 0;
        }

        if (wait.wait_mode & SCE_EVENT_WAITCLEAR_PAT) {
            event->flags &= ~waiting_flags;
        }

        return true;
    });
    record_eventflag_setter(evfId, thread_id);

    return 0;
}

bool eventflag_wait_at_once(KernelState &kernel, ThreadState &thread, SceUID event_id, SceUInt32 pattern, SceUInt32 mode, SceUInt32 *result) {
    if (LOG_SYNC_PRIMITIVES || thread.may_continue_restored_wait())
        return false;
    EventFlag *const event = recent_object(kernel, thread, event_id, kernel.eventflags);
    if (!event)
        return false;
    const auto guard = event->lock();
    if (!guard || !pattern || !eventflag_mode_exists(mode) || (!(event->attr & 0x1000) && !event->waiters.empty()))
        return false;
    if (!((mode & SCE_EVENT_WAITOR) ? (event->flags & pattern) != 0 : (event->flags & pattern) == pattern))
        return false;
    takes_at_once(*event, thread);
    if (result)
        *result = event->flags;
    if (mode & SCE_EVENT_WAITCLEAR)
        event->flags = 0;
    if (mode & SCE_EVENT_WAITCLEAR_PAT)
        event->flags &= ~pattern;
    return true;
}

bool eventflag_set_at_once(KernelState &kernel, ThreadState &thread, SceUID event_id, SceUInt32 pattern) {
    if (LOG_SYNC_PRIMITIVES)
        return false;
    EventFlag *const event = recent_object(kernel, thread, event_id, kernel.eventflags);
    if (!event)
        return false;
    const auto guard = event->lock();
    if (!guard || event->waiters.front())
        return false;
    event->flags |= pattern;
    made_ready(*event);
    record_eventflag_setter(event_id, thread.id);
    return true;
}

bool eventflag_clear_at_once(KernelState &kernel, ThreadState &thread, SceUID event_id, SceUInt32 pattern) {
    if (LOG_SYNC_PRIMITIVES)
        return false;
    EventFlag *const event = recent_object(kernel, thread, event_id, kernel.eventflags);
    if (!event)
        return false;
    const auto guard = event->lock();
    if (!guard)
        return false;
    event->flags &= pattern;
    return true;
}

SceInt32 eventflag_cancel(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID event_id, SceUInt32 pattern, SceUInt32 *num_wait_threads) {
    assert(event_id >= 0);

    const EventFlagPtr event = find_sync_object(kernel, event_id, kernel.eventflags);
    if (!event) {
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_EVF_ID);
    }

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {} existing_flags: {:#b} waiting_threads: {}",
            export_name, event->uid, thread_id, event->name, event->attr, event->flags, event->waiters.size());
    }

    auto event_lock = event->lock();
    if (!event_lock)
        return SCE_KERNEL_ERROR_UNKNOWN_EVF_ID;

    const auto set_out_bits = [&](auto &waiter) {
        if (waiter.entry.out_bits)
            *waiter.entry.out_bits = pattern;
        return true;
    };
    const auto nb_threads = static_cast<SceUInt32>(event->waiters.wake_if(set_out_bits, SCE_KERNEL_ERROR_WAIT_CANCEL));

    event->flags = pattern;

    if (num_wait_threads)
        *num_wait_threads = nb_threads;

    return SCE_KERNEL_OK;
}

int eventflag_delete(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID event_id) {
    return remove_sync_object(kernel.eventflags, kernel.mutex, event_id) ? SCE_KERNEL_OK : SCE_KERNEL_ERROR_UNKNOWN_EVF_ID;
}

// *************
// * Msg Pipe  *
// *************

SceUID msgpipe_create(KernelState &kernel, const char *export_name, const char *name, SceUID thread_id, SceUInt attr, SceSize bufSize) {
    if (!name)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);
    if (attr & ~allowed_attr::msg_pipe)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ATTR);
    if ((strlen(name) > 31) && ((attr & 0x80) == 0x80)) {
        return RET_ERROR(SCE_KERNEL_ERROR_UID_NAME_TOO_LONG);
    }

    const SceUID uid = kernel.get_next_uid();

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" attr: {}",
            export_name, uid, thread_id, name, attr);
    }

    if (bufSize == 0)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_SIZE);

    const MsgPipePtr msgpipe = std::make_shared<MsgPipe>(attr, bufSize);

    msgpipe->attr = attr;
    msgpipe->uid = uid;
    strncpy(msgpipe->name, name, KERNELOBJECT_MAX_NAME_LENGTH);

    const std::lock_guard<std::mutex> kernel_lock(kernel.mutex);
    kernel.msgpipes.emplace(uid, msgpipe);

    return uid;
}

SceUID msgpipe_find(KernelState &kernel, const char *export_name, const char *pName) {
    if (strlen(pName) > KERNELOBJECT_MAX_NAME_LENGTH)
        return RET_ERROR(SCE_KERNEL_ERROR_UID_NAME_TOO_LONG);

    if (LOG_SYNC_PRIMITIVES)
        LOG_DEBUG("{}: name: \"{}\"", export_name, pName);

    const std::lock_guard<std::mutex> kernel_lock(kernel.mutex);

    const auto it = std::find_if(kernel.msgpipes.begin(), kernel.msgpipes.end(), [=](const auto &msg_pipe) {
        return can_be_opened(msg_pipe.second->attr) && strncmp(msg_pipe.second->name, pName, KERNELOBJECT_MAX_NAME_LENGTH) == 0;
    });

    if (it != kernel.msgpipes.end())
        return it->first;

    return RET_ERROR(SCE_KERNEL_ERROR_UID_CANNOT_FIND_BY_NAME);
}

// The rules of the console (measured, program twin15): the waiting threads of a side are served in their order, the bytes go to
// or come from the first one as soon as there are any (also when it waits for more), and whatever that makes possible for the
// others happens at once.

// True when it has what it asked for.
static bool msgpipe_take(ByteRingBuffer &buffer, MsgPipe::WaitEntry &entry) {
    if (entry.peek) {
        if (buffer.Used() < (entry.all ? entry.size : std::min<SceSize>(entry.size, 1)))
            return false;
        entry.done = static_cast<SceSize>(buffer.Peek(entry.data, entry.size));
        return true;
    }
    entry.done += static_cast<SceSize>(buffer.Remove(entry.data + entry.done, entry.size - entry.done));
    return entry.done == entry.size || (!entry.all && entry.done > 0);
}

static bool msgpipe_put(ByteRingBuffer &buffer, MsgPipe::WaitEntry &entry) {
    entry.done += static_cast<SceSize>(buffer.Insert(entry.data + entry.done, entry.size - entry.done));
    return entry.done == entry.size || (!entry.all && entry.done > 0);
}

// Word of the continuation that has the bytes moved so far: a wait restored from a save state goes on from there.
static constexpr std::size_t msgpipe_done_word = 6;

static bool msgpipe_serve_side(ByteRingBuffer &buffer, WaitQueue<MsgPipe::WaitEntry> &side, bool (*move)(ByteRingBuffer &, MsgPipe::WaitEntry &)) {
    bool moved = false;
    while (auto *waiter = side.front()) {
        const SceSize before = waiter->entry.done;
        const bool complete = move(buffer, waiter->entry);
        if (waiter->entry.done != before) {
            moved = true;
            if (const auto record = waiter->continuation.lock()) {
                const std::lock_guard guard(record->mutex);
                record->state.args[msgpipe_done_word] = waiter->entry.done;
            }
        }
        if (!complete)
            break;
        side.wake(*waiter);
    }
    return moved;
}

// Under the lock of the pipe.
static void msgpipe_serve(MsgPipe &pipe) {
    while (msgpipe_serve_side(pipe.data_buffer, pipe.receivers, msgpipe_take) | msgpipe_serve_side(pipe.data_buffer, pipe.senders, msgpipe_put)) {
    }
}

static SceSize msgpipe_transfer(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID msgPipeId, bool is_send, SceUInt32 waitMode, char *data, SceSize size, SceUInt32 *pTimeout, bool callbacks, SceSize *result_output, bool bridge_result, SceSize *moved) {
    const MsgPipePtr msgpipe = find_wait_object(kernel, msgPipeId, kernel.msgpipes);
    if (!msgpipe)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_MSG_PIPE_ID);

    if (LOG_SYNC_PRIMITIVES) {
        LOG_DEBUG("{}: uid: {} thread_id: {} name: \"{}\" pipe attr: {} wait_mode: {:#b} senders: {} receivers: {}",
            export_name, msgpipe->uid, thread_id, msgpipe->name, msgpipe->attr, waitMode,
            msgpipe->senders.size(), msgpipe->receivers.size());
    }

    if (waitMode & ~(SCE_KERNEL_MSG_PIPE_MODE_FULL | SCE_KERNEL_MSG_PIPE_MODE_DONT_WAIT | SCE_KERNEL_MSG_PIPE_MODE_DONT_REMOVE))
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_MODE);
    if (size > msgpipe->data_buffer.Capacity())
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_SIZE);

    const ThreadStatePtr thread = kernel.get_thread(thread_id);
    if (!thread) // the thread is being torn down so fail its last import instead of crashing the process
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);
    WaitContinuationScope continuation(*thread, is_send ? WaitOperation::pipe_send : WaitOperation::pipe_recv,
        { static_cast<uint32_t>(msgPipeId), waitMode, thread->guest_address(data), size, thread->guest_address(result_output), static_cast<uint32_t>(bridge_result) }, pTimeout, callbacks, deadline_from(pTimeout));
    continuation.record->object = msgpipe;
    auto msgpipe_lock = continuation.resuming ? std::unique_lock(msgpipe->mutex) : msgpipe->lock();
    if (!msgpipe_lock)
        return SCE_KERNEL_ERROR_UNKNOWN_MSG_PIPE_ID;

    auto &own_side = is_send ? msgpipe->senders : msgpipe->receivers;
    const auto move = is_send ? msgpipe_put : msgpipe_take;
    const bool all = waitMode & SCE_KERNEL_MSG_PIPE_MODE_FULL;
    MsgPipe::WaitEntry entry{ .data = data, .size = size, .done = 0, .all = all, .peek = !is_send && (waitMode & SCE_KERNEL_MSG_PIPE_MODE_DONT_REMOVE) };

    if (!continuation.resuming) {
        const bool my_turn = own_side.would_be_first(thread->priority);
        if (waitMode & SCE_KERNEL_MSG_PIPE_MODE_DONT_WAIT) {
            const std::size_t possible = is_send ? msgpipe->data_buffer.Free() : msgpipe->data_buffer.Used();
            if (!my_turn || (all ? possible < size : possible == 0) || (!is_send && size == 0)) {
                if (result_output && !(is_send && all))
                    *result_output = 0;
                return is_send ? SCE_KERNEL_ERROR_MSG_PIPE_FULL : SCE_KERNEL_ERROR_MSG_PIPE_EMPTY;
            }
        }
        if (my_turn) {
            for (;;) {
                const SceSize before = entry.done;
                const bool complete = move(msgpipe->data_buffer, entry);
                if (is_send)
                    made_ready(*msgpipe);
                else if (entry.done != before)
                    takes_at_once(*msgpipe, *thread);
                // the other side may have something for the room or the bytes that this made
                msgpipe_serve(*msgpipe);
                if (complete)
                    return entry.done;
                if (entry.done == before)
                    break;
            }
        }
        const std::lock_guard guard(continuation.record->mutex);
        continuation.record->state.args[msgpipe_done_word] = entry.done;
    }

    const Deadline deadline = continuation.deadline();
    const WaitResult r = own_side.wait(msgpipe_lock, thread, { SCE_KERNEL_WAITTYPE_MSG_PIPE, msgPipeId }, entry, deadline, callbacks);
    writeback_timeout(pTimeout, deadline);
    SceSize done;
    {
        const std::lock_guard guard(continuation.record->mutex);
        done = continuation.record->state.args[msgpipe_done_word];
    }
    if (r && *r == SCE_KERNEL_OK)
        return done;
    if (result_output)
        *result_output = done;
    if (moved)
        *moved = done;
    // the first in the line gave up: the next one may be content with less
    if (!msgpipe->deleted.load(std::memory_order_relaxed))
        msgpipe_serve(*msgpipe);
    return guest_result(r);
}

SceSize msgpipe_recv(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID msgPipeId, SceUInt32 waitMode, void *pRecvBuf, SceSize recvSize, SceUInt32 *pTimeout, bool callbacks, SceSize *result_output, bool bridge_result, SceSize *moved) {
    return msgpipe_transfer(kernel, export_name, thread_id, msgPipeId, false, waitMode, static_cast<char *>(pRecvBuf), recvSize, pTimeout, callbacks, result_output, bridge_result, moved);
}

SceSize msgpipe_send(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID msgPipeId, SceUInt32 waitMode, const void *pSendBuf, SceSize sendSize, SceUInt32 *pTimeout, bool callbacks, SceSize *result_output, bool bridge_result, SceSize *moved) {
    return msgpipe_transfer(kernel, export_name, thread_id, msgPipeId, true, waitMode, static_cast<char *>(const_cast<void *>(pSendBuf)), sendSize, pTimeout, callbacks, result_output, bridge_result, moved);
}

SceInt32 msgpipe_delete(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID msgpipe_id) {
    return remove_sync_object(kernel.msgpipes, kernel.mutex, msgpipe_id) ? SCE_KERNEL_OK : SCE_KERNEL_ERROR_UNKNOWN_MSG_PIPE_ID;
}

SceInt32 timer_delete(KernelState &kernel, const char *export_name, SceUID timer_id) {
    return remove_sync_object(kernel.timers, kernel.mutex, timer_id) ? SCE_KERNEL_OK : SCE_KERNEL_ERROR_UNKNOWN_TIMER_ID;
}

SceInt32 timer_cancel(KernelState &kernel, const char *export_name, SceUID timer_id, SceUInt32 *num_wait_threads) {
    const TimerPtr timer = lock_and_find(timer_id, kernel.timers, kernel.mutex);
    auto guard = timer ? timer->lock() : std::unique_lock<std::mutex>();
    if (!guard)
        return SCE_KERNEL_ERROR_UNKNOWN_TIMER_ID;
    const auto count = static_cast<SceUInt32>(timer->waiters.wake_all(SCE_KERNEL_ERROR_WAIT_CANCEL));
    timer->is_repeat = false;
    timer->is_pulse = false;
    timer->event_interval = 0;
    timer->next_event = std::numeric_limits<uint64_t>::max();
    if (num_wait_threads)
        *num_wait_threads = count;
    return SCE_KERNEL_OK;
}

SceInt32 simple_event_cancel(KernelState &kernel, const char *export_name, SceUID event_id, SceUInt32 *num_wait_threads) {
    const SimpleEventPtr event = lock_and_find(event_id, kernel.simple_events, kernel.mutex);
    if (!event) {
        const auto result = timer_cancel(kernel, export_name, event_id, num_wait_threads);
        return result == SCE_KERNEL_ERROR_UNKNOWN_TIMER_ID ? SCE_KERNEL_ERROR_UNKNOWN_EVENT_ID : result;
    }
    auto guard = event->lock();
    if (!guard)
        return SCE_KERNEL_ERROR_UNKNOWN_EVENT_ID;
    const auto count = static_cast<SceUInt32>(event->waiters.wake_all(SCE_KERNEL_ERROR_WAIT_CANCEL));
    if (num_wait_threads)
        *num_wait_threads = count;
    return SCE_KERNEL_OK;
}

SceInt32 mutex_cancel(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID mutex_id, SceInt32 new_count, SceUInt32 *num_wait_threads) {
    const auto thread = kernel.get_thread(thread_id);
    if (!thread)
        return SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID;
    const auto mutex = find_mutex(kernel, mutex_id, SyncWeight::Heavy);
    auto guard = mutex ? mutex->lock() : std::unique_lock<std::mutex>();
    if (!guard)
        return SCE_KERNEL_ERROR_UNKNOWN_MUTEX_ID;
    if (new_count == -1)
        new_count = mutex->init_count;
    if (new_count < 0 || (new_count > 1 && !(mutex->attr & SCE_KERNEL_MUTEX_ATTR_RECURSIVE)))
        return SCE_KERNEL_ERROR_ILLEGAL_COUNT;
    const auto count = static_cast<SceUInt32>(mutex->waiters.wake_all(SCE_KERNEL_ERROR_WAIT_CANCEL));
    mutex->lock_count = new_count;
    mutex->owner = new_count > 0 ? thread->id : 0;
    if (num_wait_threads)
        *num_wait_threads = count;
    return SCE_KERNEL_OK;
}

SceInt32 rwlock_cancel(KernelState &kernel, const char *export_name, SceUID thread_id, SceUID rwlock_id, SceUInt32 *num_readers, SceUInt32 *num_writers, SceInt32 flag) {
    const auto thread = kernel.get_thread(thread_id);
    if (!thread)
        return SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID;
    const auto rwlock = lock_and_find(rwlock_id, kernel.rwlocks, kernel.mutex);
    auto guard = rwlock ? rwlock->lock() : std::unique_lock<std::mutex>();
    if (!guard)
        return SCE_KERNEL_ERROR_UNKNOWN_RW_LOCK_ID;
    const auto writers = static_cast<SceUInt32>(rwlock->waiters.wake_if([](auto &waiter) { return waiter.entry.is_write; }, SCE_KERNEL_ERROR_WAIT_CANCEL));
    const auto readers = static_cast<SceUInt32>(rwlock->waiters.wake_all(SCE_KERNEL_ERROR_WAIT_CANCEL));
    rwlock->reset();
    if (flag & SCE_KERNEL_RW_LOCK_CANCEL_WITH_WRITE_LOCK)
        rwlock->take(thread->id, true);
    if (num_readers)
        *num_readers = readers;
    if (num_writers)
        *num_writers = writers;
    return SCE_KERNEL_OK;
}

SceInt32 msgpipe_cancel(KernelState &kernel, const char *export_name, SceUID msgpipe_id, SceUInt32 *num_senders, SceUInt32 *num_receivers) {
    const auto pipe = lock_and_find(msgpipe_id, kernel.msgpipes, kernel.mutex);
    auto guard = pipe ? pipe->lock() : std::unique_lock<std::mutex>();
    if (!guard)
        return SCE_KERNEL_ERROR_UNKNOWN_MSG_PIPE_ID;
    const auto senders = static_cast<SceUInt32>(pipe->senders.wake_all(SCE_KERNEL_ERROR_WAIT_CANCEL));
    const auto receivers = static_cast<SceUInt32>(pipe->receivers.wake_all(SCE_KERNEL_ERROR_WAIT_CANCEL));
    pipe->data_buffer.Clear();
    if (num_senders)
        *num_senders = senders;
    if (num_receivers)
        *num_receivers = receivers;
    return SCE_KERNEL_OK;
}
