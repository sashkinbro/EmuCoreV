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

#include "SceThreadmgr.h"
#include <modules/module_parent.h>
#include <util/guest_clock.h>

#include <cpu/functions.h>
#include <kernel/callback.h>
#include <kernel/kernel_arith.h>
#include <kernel/state.h>
#include <kernel/sync_primitives.h>
#include <kernel/thread_attr.h>
#include <kernel/types.h>
#include <kernel/uid_class.h>
#include <packages/functions.h>

#include <util/lock_and_find.h>

#include <bit>
#include <chrono>
#include <thread>
#include <utility>

#include <util/tracy.h>
TRACY_MODULE_NAME(SceThreadmgr);

// The console fills in as much of the information as the caller has room for and names the real size.
template <class Info>
static bool info_fits(const Info *info) {
    return info->size <= sizeof(Info);
}
template <class Info>
static void give_info(Info *out, Info info) {
    const SceSize room = out->size;
    info.size = sizeof(Info);
    memcpy(out, &info, room);
}

inline static uint64_t get_current_time() {
    return guest_clock::now_us();
}

EXPORT(int, __sceKernelCreateLwMutex, Ptr<SceKernelLwMutexWork> workarea, const char *name, unsigned int attr, Ptr<SceKernelCreateLwMutex_opt> opt) {
    TRACY_FUNC(__sceKernelCreateLwMutex, workarea, name, attr, opt);
    assert(opt.get(emuenv.mem)->init_count >= 0);

    const SceUID uid = mutex_create(emuenv.kernel, emuenv.mem, export_name, name, thread_id, attr, opt.get(emuenv.mem)->init_count, workarea, SyncWeight::Light);
    if (uid < 0)
        return uid;
    return SCE_KERNEL_OK;
}

EXPORT(SceInt32, _sceKernelCancelEvent, SceUID event_id, SceUInt32 *num_wait_threads) {
    TRACY_FUNC(_sceKernelCancelEvent, event_id, num_wait_threads);
    return simple_event_cancel(emuenv.kernel, export_name, event_id, num_wait_threads);
}

EXPORT(SceInt32, _sceKernelCancelEventFlag, SceUID event_id, SceUInt pattern, SceUInt32 *num_wait_thread) {
    TRACY_FUNC(_sceKernelCancelEventFlag, event_id, pattern, num_wait_thread);
    return eventflag_cancel(emuenv.kernel, export_name, thread_id, event_id, pattern, num_wait_thread);
}

EXPORT(int, _sceKernelCancelEventWithSetPattern) {
    TRACY_FUNC(_sceKernelCancelEventWithSetPattern);
    return UNIMPLEMENTED();
}

EXPORT(SceInt32, _sceKernelCancelMsgPipe, SceUID msgpipe_id, SceUInt32 *num_senders, SceUInt32 *num_receivers) {
    TRACY_FUNC(_sceKernelCancelMsgPipe, msgpipe_id, num_senders, num_receivers);
    return msgpipe_cancel(emuenv.kernel, export_name, msgpipe_id, num_senders, num_receivers);
}

EXPORT(SceInt32, _sceKernelCancelMutex, SceUID mutex_id, SceInt32 new_count, SceUInt32 *num_wait_threads) {
    TRACY_FUNC(_sceKernelCancelMutex, mutex_id, new_count, num_wait_threads);
    return mutex_cancel(emuenv.kernel, export_name, thread_id, mutex_id, new_count, num_wait_threads);
}

EXPORT(SceInt32, _sceKernelCancelRWLock, SceUID rwlock_id, SceUInt32 *num_readers, SceUInt32 *num_writers, SceInt32 flag) {
    TRACY_FUNC(_sceKernelCancelRWLock, rwlock_id, num_readers, num_writers, flag);
    return rwlock_cancel(emuenv.kernel, export_name, thread_id, rwlock_id, num_readers, num_writers, flag);
}

EXPORT(int, _sceKernelCancelSema, SceUID semaId, SceInt32 setCount, SceUInt32 *pNumWaitThreads) {
    TRACY_FUNC(_sceKernelCancelSema, semaId, setCount, pNumWaitThreads);
    return semaphore_cancel(emuenv.kernel, export_name, thread_id, semaId, setCount, pNumWaitThreads);
}

EXPORT(SceInt32, _sceKernelCancelTimer, SceUID timer_id, SceUInt32 *num_wait_threads) {
    TRACY_FUNC(_sceKernelCancelTimer, timer_id, num_wait_threads);
    return timer_cancel(emuenv.kernel, export_name, timer_id, num_wait_threads);
}

EXPORT(SceUID, _sceKernelCreateCond, const char *pName, SceUInt32 attr, SceUID mutexId, const SceKernelCondOptParam *pOptParam) {
    TRACY_FUNC(_sceKernelCreateCond, pName, attr, mutexId, pOptParam);
    return condvar_create(emuenv.kernel, emuenv.mem, export_name, pName, thread_id, attr, mutexId, Ptr<SceKernelLwCondWork>(0), SyncWeight::Heavy);
}

EXPORT(SceUID, _sceKernelCreateEventFlag, const char *pName, SceUInt32 attr, SceUInt32 initPattern, const SceKernelEventFlagOptParam *pOptParam) {
    TRACY_FUNC(_sceKernelCreateEventFlag, pName, attr, initPattern, pOptParam);
    return eventflag_create(emuenv.kernel, export_name, thread_id, pName, attr, initPattern);
}

EXPORT(int, _sceKernelCreateLwCond, Ptr<SceKernelLwCondWork> workarea, const char *name, SceUInt attr, Ptr<SceKernelCreateLwCond_opt> opt) {
    TRACY_FUNC(_sceKernelCreateLwCond, workarea, name, attr, opt);
    const auto mutex_workarea = opt.get(emuenv.mem)->workarea_mutex;
    if (!mutex_workarea)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);
    const auto assoc_mutex_uid = mutex_workarea.get(emuenv.mem)->uid;

    const SceUID uid = condvar_create(emuenv.kernel, emuenv.mem, export_name, name, thread_id, attr, assoc_mutex_uid, workarea, SyncWeight::Light);
    if (uid < 0)
        return uid;
    return SCE_KERNEL_OK;
}

EXPORT(int, _sceKernelCreateMsgPipeWithLR) {
    TRACY_FUNC(_sceKernelCreateMsgPipeWithLR);
    return UNIMPLEMENTED();
}

EXPORT(int, _sceKernelCreateMutex, const char *name, SceUInt attr, int init_count, SceKernelMutexOptParam *opt_param) {
    TRACY_FUNC(_sceKernelCreateMutex, name, attr, init_count, opt_param);
    if ((attr & SCE_KERNEL_MUTEX_ATTR_CEILING) && !opt_param) // the priority is in there
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT);
    return mutex_create(emuenv.kernel, emuenv.mem, export_name, name, thread_id, attr, init_count, Ptr<SceKernelLwMutexWork>(0), SyncWeight::Heavy);
}

EXPORT(SceUID, _sceKernelCreateRWLock, const char *name, SceUInt32 attr, SceKernelMutexOptParam *opt_param) {
    TRACY_FUNC(_sceKernelCreateRWLock, name, attr, opt_param);
    return rwlock_create(emuenv.kernel, emuenv.mem, export_name, name, thread_id, attr);
}

EXPORT(int, _sceKernelCreateSema, const char *name, SceUInt attr, int initVal, Ptr<SceKernelCreateSema_opt> opt) {
    TRACY_FUNC(_sceKernelCreateSema, name, attr, initVal, opt);
    return semaphore_create(emuenv.kernel, export_name, name, thread_id, attr, initVal, opt.get(emuenv.mem)->maxVal);
}

EXPORT(int, _sceKernelCreateSema_16XX, const char *name, SceUInt attr, int initVal, Ptr<SceKernelCreateSema_opt> opt) {
    TRACY_FUNC(_sceKernelCreateSema_16XX, name, attr, initVal, opt);
    // The function of old games takes a highest count of 0 (measured, program twin55; Escape Plan stops at its start when it is refused).
    return semaphore_create(emuenv.kernel, export_name, name, thread_id, attr, initVal, opt.get(emuenv.mem)->maxVal, true);
}

EXPORT(SceUID, _sceKernelCreateSimpleEvent, const char *name, SceUInt32 attr, SceUInt32 init_pattern, const SceKernelSimpleEventOptParam *pOptParam) {
    TRACY_FUNC(_sceKernelCreateSimpleEvent, name, attr, init_pattern, pOptParam);
    return simple_event_create(emuenv.kernel, emuenv.mem, export_name, name, thread_id, attr, init_pattern);
}

EXPORT(int, _sceKernelCreateTimer, const char *name, SceUInt32 attr, const uint32_t *opt_params) {
    TRACY_FUNC(_sceKernelCreateTimer, name, attr, opt_params);
    return timer_create(emuenv.kernel, emuenv.mem, export_name, name, thread_id, attr);
}

EXPORT(int, _sceKernelDeleteLwCond, Ptr<SceKernelLwCondWork> workarea) {
    TRACY_FUNC(_sceKernelDeleteLwCond, workarea);
    SceUID lightweight_condition_id = workarea.get(emuenv.mem)->uid;

    return condvar_delete(emuenv.kernel, export_name, thread_id, lightweight_condition_id, SyncWeight::Light);
}

EXPORT(int, _sceKernelDeleteLwMutex, Ptr<SceKernelLwMutexWork> workarea) {
    TRACY_FUNC(_sceKernelDeleteLwMutex, workarea);
    if (!workarea)
        return SCE_KERNEL_ERROR_ILLEGAL_ADDR;

    const auto lightweight_mutex_id = workarea.get(emuenv.mem)->uid;

    return mutex_delete(emuenv.kernel, export_name, thread_id, lightweight_mutex_id, SyncWeight::Light);
}

EXPORT(int, _sceKernelExitCallback) {
    TRACY_FUNC(_sceKernelExitCallback);
    return UNIMPLEMENTED();
}

EXPORT(SceInt32, _sceKernelGetCallbackInfo, SceUID callbackId, SceKernelCallbackInfo *pInfo) {
    TRACY_FUNC(_sceKernelGetCallbackInfo, callbackId, pInfo);
    const CallbackPtr cb = lock_and_find(callbackId, emuenv.kernel.callbacks, emuenv.kernel.mutex);

    if (!cb)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_CALLBACK_ID);

    if (!pInfo)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR); // TODO check result

    if (!info_fits(pInfo))
        return RET_ERROR(SCE_KERNEL_ERROR_NO_MEMORY);
    SceKernelCallbackInfo told{};

    told.callbackId = callbackId;
    strncpy(told.name, cb->get_name().c_str(), KERNELOBJECT_MAX_NAME_LENGTH);
    told.name[KERNELOBJECT_MAX_NAME_LENGTH] = '\0';
    told.attr = 0;
    told.threadId = cb->get_owner_thread_id();
    told.callbackFunc = cb->get_callback_function();
    told.notifyId = cb->get_notifier_id();
    told.notifyArg = cb->get_notify_arg();
    told.pCommon = cb->get_user_common_ptr();

    give_info(pInfo, told);
    return SCE_KERNEL_OK;
}

EXPORT(SceInt32, _sceKernelGetCondInfo, SceUID condId, Ptr<SceKernelCondInfo> pInfo) {
    TRACY_FUNC(_sceKernelGetCondInfo, condId, pInfo);
    const CondvarPtr condvar = lock_and_find(condId, emuenv.kernel.condvars, emuenv.kernel.mutex);
    auto object_lock = condvar ? condvar->lock() : std::unique_lock<std::mutex>();
    if (!object_lock)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_COND_ID);

    SceKernelCondInfo *info = pInfo.get(emuenv.mem);
    if (!info)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);

    if (!info_fits(info))
        return RET_ERROR(SCE_KERNEL_ERROR_NO_MEMORY);
    SceKernelCondInfo told{};

    told.condId = condId;
    strncpy(told.name, condvar->name, KERNELOBJECT_MAX_NAME_LENGTH + 1);
    told.attr = condvar->attr;
    told.mutexId = condvar->associated_mutex->uid;
    told.numWaitThreads = condvar->waiters.size();

    give_info(info, told);
    return SCE_KERNEL_OK;
}

EXPORT(SceInt32, _sceKernelGetEventFlagInfo, SceUID evfId, Ptr<SceKernelEventFlagInfo> pInfo) {
    TRACY_FUNC(_sceKernelGetEventFlagInfo, evfId, pInfo);
    const EventFlagPtr eventflag = lock_and_find(evfId, emuenv.kernel.eventflags, emuenv.kernel.mutex);
    auto object_lock = eventflag ? eventflag->lock() : std::unique_lock<std::mutex>();
    if (!object_lock)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_EVF_ID);

    SceKernelEventFlagInfo *info = pInfo.get(emuenv.mem);
    if (!info)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);

    if (!info_fits(info))
        return RET_ERROR(SCE_KERNEL_ERROR_NO_MEMORY);
    SceKernelEventFlagInfo told{};

    told.evfId = evfId;
    strncpy(told.name, eventflag->name, KERNELOBJECT_MAX_NAME_LENGTH + 1);
    told.attr = eventflag->attr;
    told.initPattern = eventflag->init_flags;
    told.currentPattern = eventflag->flags;
    told.numWaitThreads = eventflag->waiters.size();

    give_info(info, told);
    return SCE_KERNEL_OK;
}

EXPORT(int, _sceKernelGetEventInfo) {
    TRACY_FUNC(_sceKernelGetEventInfo);
    return UNIMPLEMENTED();
}

EXPORT(SceInt32, _sceKernelGetEventPattern, SceUID event_id, SceUInt32 *get_pattern) {
    TRACY_FUNC(_sceKernelGetEventPattern, event_id, get_pattern);
    const SimpleEventPtr event = lock_and_find(event_id, emuenv.kernel.simple_events, emuenv.kernel.mutex);
    auto object_lock = event ? event->lock() : std::unique_lock<std::mutex>();
    if (!object_lock)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_EVENT_ID);
    if (!get_pattern)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);

    *get_pattern = event->pattern;
    return SCE_KERNEL_OK;
}

EXPORT(int, _sceKernelGetLwCondInfo) {
    TRACY_FUNC(_sceKernelGetLwCondInfo);
    return UNIMPLEMENTED();
}

EXPORT(int, _sceKernelGetLwCondInfoById) {
    TRACY_FUNC(_sceKernelGetLwCondInfoById);
    return UNIMPLEMENTED();
}

EXPORT(int, _sceKernelGetLwMutexInfoById, SceUID lightweight_mutex_id, Ptr<SceKernelLwMutexInfo> info, SceSize size) {
    TRACY_FUNC(_sceKernelGetLwMutexInfoById, lightweight_mutex_id, info, size);
    SceKernelLwMutexInfo *info_data = info.get(emuenv.mem);
    SceSize info_size = info_data->size;
    SceKernelLwMutexInfo info_data_local;
    if (info_size < sizeof(SceKernelLwMutexInfo)) {
        info_data = &info_data_local;
        info_data_local.size = info_size;
    }
    MutexPtr mutex = mutex_get(emuenv.kernel, export_name, thread_id, lightweight_mutex_id, SyncWeight::Light);
    auto object_lock = mutex ? mutex->lock() : std::unique_lock<std::mutex>();
    if (object_lock) {
        info_data->uid = lightweight_mutex_id;
        strncpy(info_data->name, mutex->name, KERNELOBJECT_MAX_NAME_LENGTH + 1);
        info_data->attr = mutex->attr;
        info_data->pWork = mutex->workarea;
        info_data->initCount = mutex->init_count;
        info_data->currentCount = mutex->lock_count;
        info_data->currentOwnerId = mutex->owner;
        info_data->numWaitThreads = static_cast<SceUInt32>(mutex->waiters.size());
        if (info_size < sizeof(SceKernelLwMutexInfo)) {
            memcpy(info.get(emuenv.mem), &info_data_local, info_size);
        } else {
            info_data->size = sizeof(SceKernelLwMutexInfo);
        }
        return SCE_KERNEL_OK;
    } else {
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_LW_MUTEX_ID);
    }
}

EXPORT(int, _sceKernelGetMsgPipeInfo) {
    TRACY_FUNC(_sceKernelGetMsgPipeInfo);
    return UNIMPLEMENTED();
}

EXPORT(int, _sceKernelGetMutexInfo, SceUID mutexId, SceKernelMutexInfo *pInfo) {
    TRACY_FUNC(_sceKernelGetMutexInfo, mutexId, pInfo);
    if (!pInfo)
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT);
    SceKernelMutexInfo *info_data = pInfo;
    SceSize info_size = info_data->size;
    SceKernelMutexInfo info_data_local;
    if (info_size < sizeof(*pInfo)) {
        info_data = &info_data_local;
        info_data_local.size = info_size;
    }
    const MutexPtr mutex = lock_and_find(mutexId, emuenv.kernel.mutexes, emuenv.kernel.mutex);
    auto object_lock = mutex ? mutex->lock() : std::unique_lock<std::mutex>();
    if (!object_lock)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_MUTEX_ID);
    info_data->mutexId = mutexId;
    strncpy(pInfo->name, mutex->name, KERNELOBJECT_MAX_NAME_LENGTH + 1);
    info_data->attr = mutex->attr;
    info_data->initCount = mutex->init_count;
    info_data->currentCount = mutex->lock_count;
    info_data->currentOwnerId = mutex->owner;
    info_data->numWaitThreads = mutex->waiters.size();
    if (info_size < sizeof(*pInfo)) {
        memcpy(pInfo, &info_data_local, info_size);
    } else {
        info_data->size = sizeof(*pInfo);
    }
    return SCE_KERNEL_OK;
}

EXPORT(int, _sceKernelGetRWLockInfo, SceUID rwlockId, SceKernelRWLockInfo *info) {
    TRACY_FUNC(_sceKernelGetRWLockInfo, rwlockId, info);
    if (!info)
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT);
    if (info->size < sizeof(SceKernelRWLockInfo))
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT);
    const RWLockPtr rwlock = lock_and_find(rwlockId, emuenv.kernel.rwlocks, emuenv.kernel.mutex);
    auto object_lock = rwlock ? rwlock->lock() : std::unique_lock<std::mutex>();
    if (!object_lock)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_RW_LOCK_ID);
    info->rwLockId = rwlock->uid;
    strncpy(info->name, rwlock->name, KERNELOBJECT_MAX_NAME_LENGTH + 1);
    info->attr = rwlock->attr;
    SceUInt32 read_waiters = 0, write_waiters = 0;
    rwlock->waiters.for_each([&](const auto &waiter) { ++(waiter.entry.is_write ? write_waiters : read_waiters); });
    // lockCount: how many times the writer has the lock, or how many readers there are
    info->lockCount = rwlock->writes > 0 ? rwlock->writes : rwlock->readers;
    info->writeOwnerId = rwlock->writer;
    info->numReadWaitThreads = read_waiters;
    info->numWriteWaitThreads = write_waiters;
    return SCE_KERNEL_OK;
}

EXPORT(SceInt32, _sceKernelGetSemaInfo, SceUID semaId, Ptr<SceKernelSemaInfo> pInfo) {
    TRACY_FUNC(_sceKernelGetSemaInfo, semaId, pInfo);
    const SemaphorePtr semaphore = lock_and_find(semaId, emuenv.kernel.semaphores, emuenv.kernel.mutex);
    auto object_lock = semaphore ? semaphore->lock() : std::unique_lock<std::mutex>();
    if (!object_lock)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_SEMA_ID);

    SceKernelSemaInfo *info = pInfo.get(emuenv.mem);
    if (!info)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);

    if (!info_fits(info))
        return RET_ERROR(SCE_KERNEL_ERROR_NO_MEMORY);
    SceKernelSemaInfo told{};

    told.attr = semaphore->attr;
    told.currentCount = semaphore->val;
    told.initCount = semaphore->init_val;
    told.maxCount = semaphore->max;
    strncpy(told.name, semaphore->name, KERNELOBJECT_MAX_NAME_LENGTH + 1);
    told.semaId = semaId;
    told.numWaitThreads = semaphore->waiters.size();

    give_info(info, told);
    return SCE_KERNEL_OK;
}

EXPORT(int, _sceKernelGetSystemInfo) {
    TRACY_FUNC(_sceKernelGetSystemInfo);
    return UNIMPLEMENTED();
}

EXPORT(SceInt32, _sceKernelGetSystemTime, SceKernelSysClock *pClock) {
    TRACY_FUNC(_sceKernelGetSystemTime, pClock);
    if (!pClock)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);
    // same clock as sceKernelGetSystemTimeWide
    *pClock = get_current_time();
    return SCE_KERNEL_OK;
}

EXPORT(int, _sceKernelGetThreadContextForVM, SceUID threadId, Ptr<SceKernelThreadCpuRegisterInfo> pCpuRegisterInfo, Ptr<SceKernelThreadVfpRegisterInfo> pVfpRegisterInfo) {
    TRACY_FUNC(_sceKernelGetThreadContextForVM, threadId, pCpuRegisterInfo, pVfpRegisterInfo);
    STUBBED("Stub");

    const ThreadStatePtr thread = emuenv.kernel.get_thread(threadId);
    if (!thread)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);

    const auto context = save_context(*thread->cpu);
    SceKernelThreadCpuRegisterInfo *infoCpu = pCpuRegisterInfo.get(emuenv.mem);
    if (infoCpu) {
        if (infoCpu->size != sizeof(*infoCpu))
            return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT_SIZE);

        infoCpu->cpsr = context.cpsr;
        memcpy(infoCpu->reg, context.cpu_registers.data(), 16 * 4);
        infoCpu->st = context.cpu_registers[13];
        infoCpu->sb = thread->stack.get() + thread->stack_size;
        infoCpu->teehbr = 0; // ThumbEE handler base: unused by the GC.
        infoCpu->tpidrurw = read_tpidrurw(*thread->cpu);
    }

    SceKernelThreadVfpRegisterInfo *infoVfp = pVfpRegisterInfo.get(emuenv.mem);
    if (infoVfp) {
        if (infoVfp->size != sizeof(*infoVfp))
            return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT_SIZE);

        infoVfp->fpscr = context.fpscr;
        memcpy(infoVfp->reg, context.fpu_registers.data(), 64 * 4);
    }

    return SCE_KERNEL_OK;
}

// The cores of a thread as a game is told them. When the game named none, one made with an old SDK (and one that states no version)
// is told all of them, a newer one 0 (measured, program twin31).
constexpr uint32_t SDK_TELLS_OPEN_CORES = 0x02100000; // not in 2.00, in 2.10
static SceInt32 told_affinity(const EmuEnvState &emuenv, const SceInt32 affinity_mask) {
    if (affinity_mask != 0 || (!emuenv.kernel.is_system_process && emuenv.kernel.compiled_sdk_version(emuenv.mem) >= SDK_TELLS_OPEN_CORES))
        return affinity_mask;
    return static_cast<SceInt32>(emuenv.kernel.process_cpu_affinity_mask());
}

EXPORT(SceInt32, _sceKernelGetThreadCpuAffinityMask, SceUID thid) {
    TRACY_FUNC(_sceKernelGetThreadCpuAffinityMask, thid);
    const ThreadStatePtr thread = emuenv.kernel.get_thread(thid ? thid : thread_id);

    if (!thread)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);

    return told_affinity(emuenv, thread->affinity_mask);
}

EXPORT(int, _sceKernelGetThreadEventInfo) {
    TRACY_FUNC(_sceKernelGetThreadEventInfo);
    return UNIMPLEMENTED();
}

EXPORT(int, _sceKernelGetThreadExitStatus, SceUID thid, SceInt32 *pExitStatus) {
    TRACY_FUNC(_sceKernelGetThreadExitStatus, thid, pExitStatus);
    const ThreadStatePtr thread = emuenv.kernel.get_thread(thid ? thid : thread_id);
    if (!thread || thread->is_gone()) {
        return SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID;
    }
    if (thread->status != ThreadStatus::dormant) {
        return SCE_KERNEL_ERROR_NOT_DORMANT;
    }
    if (thread->never_ran())
        return SCE_KERNEL_ERROR_DORMANT;
    if (pExitStatus) {
        *pExitStatus = thread->returned_value;
    }
    return 0;
}

EXPORT(SceInt32, _sceKernelGetThreadInfo, SceUID threadId, Ptr<SceKernelThreadInfo> pInfo) {
    TRACY_FUNC(_sceKernelGetThreadInfo, threadId, pInfo);
    STUBBED("STUB");

    const ThreadStatePtr thread = emuenv.kernel.get_thread(threadId ? threadId : thread_id);
    if (!thread)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);

    SceKernelThreadInfo *info = pInfo.get(emuenv.mem);
    if (!info)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);

    if (!info_fits(info))
        return RET_ERROR(SCE_KERNEL_ERROR_NO_MEMORY);
    SceKernelThreadInfo told{};

    // TODO: SCE_KERNEL_ERROR_ILLEGAL_CONTEXT check

    const std::lock_guard<std::mutex> lock(thread->mutex);
    told.processId = 1;
    strncpy(told.name, thread->name.c_str(), KERNELOBJECT_MAX_NAME_LENGTH);
    told.stack = Ptr<void>(thread->stack.get());
    told.stackSize = thread->stack_size;
    told.initPriority = thread->init_priority;
    told.currentPriority = thread->priority;
    told.initCpuAffinityMask = told_affinity(emuenv, thread->init_affinity_mask);
    told.currentCpuAffinityMask = told_affinity(emuenv, thread->affinity_mask);
    const uint32_t process_cpus = emuenv.kernel.process_cpu_affinity_mask();
    const uint32_t user_cpus = (thread->affinity_mask ? static_cast<uint32_t>(thread->affinity_mask) & process_cpus : process_cpus) >> 16;
    // the core the scheduler gave it; before the first time the first one it may have
    told.lastExecutedCpuId = thread->sched_ticket.last_core();
    told.currentCpuId = -1; // a thread that does not run has none
    if (thread->status == ThreadStatus::running)
        told.currentCpuId = told.lastExecutedCpuId >= 0 ? told.lastExecutedCpuId : user_cpus ? std::countr_zero(user_cpus) : 0;
    told.attr = 0x80000000;
    told.changeCpuCount = told.lastExecutedCpuId < 0 ? -1 : 0;
    told.entry = SceKernelThreadEntry(thread->entry_point);
    told.status = std::to_underlying(thread->status);
    told.waitType = thread->wait_target.type;
    told.waitId = told.waitType ? thread->wait_target.id : -1;
    if (thread->status == ThreadStatus::dormant) {
        told.exitStatus = thread->returned_value;
    }
    give_info(info, told);
    return SCE_KERNEL_OK;
}

EXPORT(int, _sceKernelGetThreadRunStatus) {
    TRACY_FUNC(_sceKernelGetThreadRunStatus);
    return UNIMPLEMENTED();
}

EXPORT(int, _sceKernelGetTimerBase) {
    TRACY_FUNC(_sceKernelGetTimerBase);
    return UNIMPLEMENTED();
}

// Not in the vitasdk headers: (timer id, SceKernelSysClock *) is provisional. Reports the time left
// until the armed event (0 when none is armed or it is already due).
EXPORT(SceInt32, _sceKernelGetTimerEventRemainingTime, SceUID timer_handle, SceKernelSysClock *pRemaining) {
    TRACY_FUNC(_sceKernelGetTimerEventRemainingTime, timer_handle, pRemaining);
    const TimerPtr timer = lock_and_find(timer_handle, emuenv.kernel.timers, emuenv.kernel.mutex);
    auto object_lock = timer ? timer->lock() : std::unique_lock<std::mutex>();
    if (!object_lock)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_TIMER_ID);
    if (!pRemaining)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);
    *pRemaining = kernel_arith::timer_event_remaining(get_current_time(), timer->next_event);
    return SCE_KERNEL_OK;
}

EXPORT(int, _sceKernelGetTimerInfo) {
    TRACY_FUNC(_sceKernelGetTimerInfo);
    return UNIMPLEMENTED();
}

EXPORT(SceInt32, _sceKernelGetTimerTime, SceUID timer_handle, SceKernelSysClock *pClock) {
    TRACY_FUNC(_sceKernelGetTimerTime, timer_handle, pClock);
    const TimerPtr timer = lock_and_find(timer_handle, emuenv.kernel.timers, emuenv.kernel.mutex);
    auto object_lock = timer ? timer->lock() : std::unique_lock<std::mutex>();
    if (!object_lock)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_TIMER_ID);
    if (!pClock)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);
    *pClock = timer->elapsed_time_at(get_current_time());
    return SCE_KERNEL_OK;
}

EXPORT(int, _sceKernelLockLwMutex, Ptr<SceKernelLwMutexWork> workarea, int lock_count, unsigned int *ptimeout) {
    TRACY_FUNC(_sceKernelLockLwMutex, workarea, lock_count, ptimeout);
    if (!workarea)
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT);

    const auto lwmutexid = workarea.get(emuenv.mem)->uid;
    return mutex_lock(emuenv.kernel, emuenv.mem, export_name, thread_id, lwmutexid, lock_count, ptimeout, SyncWeight::Light, false);
}

EXPORT(int, _sceKernelLockMutex, SceUID mutexid, int lock_count, unsigned int *timeout) {
    TRACY_FUNC(_sceKernelLockMutex, mutexid, lock_count, timeout);
    return mutex_lock(emuenv.kernel, emuenv.mem, export_name, thread_id, mutexid, lock_count, timeout, SyncWeight::Heavy, false);
}

EXPORT(SceInt32, _sceKernelLockMutexCB, SceUID mutexId, SceInt32 lockCount, SceUInt32 *pTimeout) {
    TRACY_FUNC(_sceKernelLockMutexCB, mutexId, lockCount, pTimeout);
    emuenv.kernel.get_thread(thread_id)->process_callbacks();
    return mutex_lock(emuenv.kernel, emuenv.mem, export_name, thread_id, mutexId, lockCount, pTimeout, SyncWeight::Heavy, true);
}

EXPORT(SceInt32, _sceKernelLockReadRWLock, SceUID lock_id, SceUInt32 *timeout) {
    TRACY_FUNC(_sceKernelLockReadRWLock, lock_id, timeout);
    return rwlock_lock(emuenv.kernel, emuenv.mem, export_name, thread_id, lock_id, timeout, false, false);
}

EXPORT(SceInt32, _sceKernelLockReadRWLockCB, SceUID lock_id, SceUInt32 *timeout) {
    TRACY_FUNC(_sceKernelLockReadRWLockCB, lock_id, timeout);
    emuenv.kernel.get_thread(thread_id)->process_callbacks();
    return rwlock_lock(emuenv.kernel, emuenv.mem, export_name, thread_id, lock_id, timeout, false, true);
}

EXPORT(SceInt32, _sceKernelLockWriteRWLock, SceUID lock_id, SceUInt32 *timeout) {
    TRACY_FUNC(_sceKernelLockWriteRWLock, lock_id, timeout);
    return rwlock_lock(emuenv.kernel, emuenv.mem, export_name, thread_id, lock_id, timeout, true, false);
}

EXPORT(SceInt32, _sceKernelLockWriteRWLockCB, SceUID lock_id, SceUInt32 *timeout) {
    TRACY_FUNC(_sceKernelLockWriteRWLockCB, lock_id, timeout);
    emuenv.kernel.get_thread(thread_id)->process_callbacks();
    return rwlock_lock(emuenv.kernel, emuenv.mem, export_name, thread_id, lock_id, timeout, true, true);
}

EXPORT(int, _sceKernelPMonThreadGetCounter) {
    TRACY_FUNC(_sceKernelPMonThreadGetCounter);
    return UNIMPLEMENTED();
}

EXPORT(int, _sceKernelPollEvent, SceUID event_id, SceUInt32 bit_pattern, SceUInt32 *result_pattern, SceUInt64 *user_data) {
    TRACY_FUNC(_sceKernelPollEvent, event_id, bit_pattern, result_pattern, user_data);
    return simple_event_waitorpoll(emuenv.kernel, export_name, thread_id, event_id, bit_pattern, result_pattern, user_data, nullptr, false, false);
}

EXPORT(int, _sceKernelPollEventFlag, SceUID event_id, unsigned int flags, unsigned int wait, unsigned int *outBits) {
    TRACY_FUNC(_sceKernelPollEventFlag, event_id, flags, wait, outBits);
    return eventflag_poll(emuenv.kernel, export_name, thread_id, event_id, flags, wait, outBits);
}

EXPORT(int, _sceKernelPulseEventWithNotifyCallback) {
    TRACY_FUNC(_sceKernelPulseEventWithNotifyCallback);
    return UNIMPLEMENTED();
}

// Vector transfers run segment by segment on the guest buffers (see kernel_arith::run_vector): a
// segment never goes through a host copy, so blocking waits and save states keep working. The
// transfer is therefore not atomic across segments. The argument layout (id, vector, count,
// wait mode, result, timeout) follows the vitasdk kernel msg_pipe.h and is otherwise provisional.
static SceInt32 msgpipe_vector_transfer(EmuEnvState &emuenv, const char *export_name, SceUID thread_id, bool is_send, SceUID msgPipeId,
    const SceKernelMsgPipeVector *pVector, SceUInt32 numVector, SceUInt32 waitMode, SceSize *pResult, SceUInt32 *pTimeout, bool callbacks) {
    if (!pVector || numVector == 0 || numVector > kernel_arith::MAX_VECTOR_SEGMENTS)
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT);
    for (SceUInt32 i = 0; i < numVector; i++) {
        if (pVector[i].size != 0 && !pVector[i].buf)
            return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);
    }
    SceUInt32 total = 0;
    const SceInt32 res = kernel_arith::run_vector(pVector, numVector, [&](const SceKernelMsgPipeVector &seg) -> SceUInt32 {
        void *buf = seg.buf.get(emuenv.mem);
        SceSize moved = 0;
        const SceSize done = is_send ? msgpipe_send(emuenv.kernel, export_name, thread_id, msgPipeId, waitMode, buf, seg.size, pTimeout, callbacks, nullptr, false, &moved)
                                     : msgpipe_recv(emuenv.kernel, export_name, thread_id, msgPipeId, waitMode, buf, seg.size, pTimeout, callbacks, nullptr, false, &moved);
        return static_cast<SceInt32>(done) < 0 && moved > 0 ? moved : done;
    },
        total);
    if (res < 0)
        return res;
    if (pResult)
        *pResult = total;
    return SCE_KERNEL_OK;
}

EXPORT(SceInt32, _sceKernelReceiveMsgPipeVector, SceUID msgPipeId, const SceKernelMsgPipeVector *pVector, SceUInt32 numVector, SceUInt32 waitMode, SceSize *pResult, SceUInt32 *pTimeout) {
    TRACY_FUNC(_sceKernelReceiveMsgPipeVector, msgPipeId, pVector, numVector, waitMode, pResult, pTimeout);
    return msgpipe_vector_transfer(emuenv, export_name, thread_id, false, msgPipeId, pVector, numVector, waitMode, pResult, pTimeout, false);
}

EXPORT(SceInt32, _sceKernelReceiveMsgPipeVectorCB, SceUID msgPipeId, const SceKernelMsgPipeVector *pVector, SceUInt32 numVector, SceUInt32 waitMode, SceSize *pResult, SceUInt32 *pTimeout) {
    TRACY_FUNC(_sceKernelReceiveMsgPipeVectorCB, msgPipeId, pVector, numVector, waitMode, pResult, pTimeout);
    emuenv.kernel.get_thread(thread_id)->process_callbacks();
    return msgpipe_vector_transfer(emuenv, export_name, thread_id, false, msgPipeId, pVector, numVector, waitMode, pResult, pTimeout, true);
}

EXPORT(int, _sceKernelRegisterThreadEventHandler, const char *name, SceUID thread_mask, SceUInt32 mask, sceKernelRegisterThreadEventHandlerOpt *opt) {
    TRACY_FUNC(_sceKernelRegisterThreadEventHandler, name, thread_mask, mask, opt);
    if (!opt)
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT);

    if (mask & SCE_KERNEL_THREAD_EVENT_TYPE_START) {
        if (emuenv.kernel.thread_event_start)
            LOG_WARN("Multiple thread handlers are not supported");

        emuenv.kernel.thread_event_start = opt->handler;
        emuenv.kernel.thread_event_start_arg = opt->common;
    }

    if (mask & SCE_KERNEL_THREAD_EVENT_TYPE_END) {
        if (emuenv.kernel.thread_event_end)
            LOG_WARN("Multiple thread handlers are not supported");

        emuenv.kernel.thread_event_end = opt->handler;
        emuenv.kernel.thread_event_end_arg = opt->common;
    }

    return SCE_KERNEL_OK;
}

EXPORT(SceInt32, _sceKernelSendMsgPipeVector, SceUID msgPipeId, const SceKernelMsgPipeVector *pVector, SceUInt32 numVector, SceUInt32 waitMode, SceSize *pResult, SceUInt32 *pTimeout) {
    TRACY_FUNC(_sceKernelSendMsgPipeVector, msgPipeId, pVector, numVector, waitMode, pResult, pTimeout);
    return msgpipe_vector_transfer(emuenv, export_name, thread_id, true, msgPipeId, pVector, numVector, waitMode, pResult, pTimeout, false);
}

EXPORT(SceInt32, _sceKernelSendMsgPipeVectorCB, SceUID msgPipeId, const SceKernelMsgPipeVector *pVector, SceUInt32 numVector, SceUInt32 waitMode, SceSize *pResult, SceUInt32 *pTimeout) {
    TRACY_FUNC(_sceKernelSendMsgPipeVectorCB, msgPipeId, pVector, numVector, waitMode, pResult, pTimeout);
    emuenv.kernel.get_thread(thread_id)->process_callbacks();
    return msgpipe_vector_transfer(emuenv, export_name, thread_id, true, msgPipeId, pVector, numVector, waitMode, pResult, pTimeout, true);
}

EXPORT(int, _sceKernelSetEventWithNotifyCallback) {
    TRACY_FUNC(_sceKernelSetEventWithNotifyCallback);
    return UNIMPLEMENTED();
}

EXPORT(int, _sceKernelSetThreadContextForVM, SceUID threadId, Ptr<SceKernelThreadCpuRegisterInfo> pCpuRegisterInfo, Ptr<SceKernelThreadVfpRegisterInfo> pVfpRegisterInfo) {
    TRACY_FUNC(_sceKernelSetThreadContextForVM, threadId, pCpuRegisterInfo, pVfpRegisterInfo);
    const ThreadStatePtr thread = emuenv.kernel.get_thread(threadId);
    if (!thread)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);

    SceKernelThreadCpuRegisterInfo *infoCpu = pCpuRegisterInfo.get(emuenv.mem);
    if (infoCpu) {
        if (infoCpu->size != sizeof(*infoCpu))
            return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT_SIZE);

        // Todo
    }

    SceKernelThreadVfpRegisterInfo *infoVfp = pVfpRegisterInfo.get(emuenv.mem);
    if (infoVfp) {
        if (infoVfp->size != sizeof(*infoVfp))
            return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT_SIZE);

        // Todo
    }

    return UNIMPLEMENTED();
}

EXPORT(int, _sceKernelSetTimerEvent, SceUID timer_handle, SceInt32 type, SceKernelSysClock *interval, SceInt32 repeats) {
    TRACY_FUNC(_sceKernelSetTimerEvent, timer_handle, type, interval, repeats);
    return timer_set(emuenv.kernel, export_name, thread_id, timer_handle, type, interval, repeats);
}

EXPORT(SceInt32, _sceKernelSetTimerTime, SceUID timer_handle, const SceKernelSysClock *pClock) {
    TRACY_FUNC(_sceKernelSetTimerTime, timer_handle, pClock);
    const TimerPtr timer = lock_and_find(timer_handle, emuenv.kernel.timers, emuenv.kernel.mutex);
    auto object_lock = timer ? timer->lock() : std::unique_lock<std::mutex>();
    if (!object_lock)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_TIMER_ID);
    if (!pClock)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);
    timer->set_elapsed_time(get_current_time(), *pClock);
    return SCE_KERNEL_OK;
}

EXPORT(int, _sceKernelSignalLwCond, Ptr<SceKernelLwCondWork> workarea) {
    TRACY_FUNC(_sceKernelSignalLwCond, workarea);
    SceUID condid = workarea.get(emuenv.mem)->uid;
    return condvar_signal(emuenv.kernel, export_name, thread_id, condid,
        Condvar::SignalTarget(Condvar::SignalTarget::Type::Any), SyncWeight::Light);
}

EXPORT(int, _sceKernelSignalLwCondAll, Ptr<SceKernelLwCondWork> workarea) {
    TRACY_FUNC(_sceKernelSignalLwCondAll, workarea);
    SceUID condid = workarea.get(emuenv.mem)->uid;
    return condvar_signal(emuenv.kernel, export_name, thread_id, condid,
        Condvar::SignalTarget(Condvar::SignalTarget::Type::All), SyncWeight::Light);
}

EXPORT(int, _sceKernelSignalLwCondTo) {
    TRACY_FUNC(_sceKernelSignalLwCondTo);
    return UNIMPLEMENTED();
}

EXPORT(int, _sceKernelStartThread, SceUID thid, SceSize arglen, Ptr<void> argp) {
    TRACY_FUNC(_sceKernelStartThread, thid, arglen, argp);
    auto thread = emuenv.kernel.get_thread(thid);

    if (!thread) {
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);
    }

    const int res = thread->start(arglen, argp, true);
    if (res < 0) {
        return RET_ERROR(res);
    }
    return res;
}

EXPORT(int, _sceKernelTryReceiveMsgPipeVector) {
    TRACY_FUNC(_sceKernelTryReceiveMsgPipeVector);
    return UNIMPLEMENTED();
}

EXPORT(int, _sceKernelTrySendMsgPipeVector) {
    TRACY_FUNC(_sceKernelTrySendMsgPipeVector);
    return UNIMPLEMENTED();
}

EXPORT(int, _sceKernelUnlockLwMutex) {
    TRACY_FUNC(_sceKernelUnlockLwMutex);
    return UNIMPLEMENTED();
}

EXPORT(SceInt32, _sceKernelWaitCond, SceUID condId, SceUInt32 *pTimeout) {
    TRACY_FUNC(_sceKernelWaitCond, condId, pTimeout);
    return condvar_wait(emuenv.kernel, emuenv.mem, export_name, thread_id, condId, pTimeout, SyncWeight::Heavy, false);
}

EXPORT(SceInt32, _sceKernelWaitCondCB, SceUID condId, SceUInt32 *pTimeout) {
    TRACY_FUNC(_sceKernelWaitCondCB, condId, pTimeout);
    emuenv.kernel.get_thread(thread_id)->process_callbacks();
    return condvar_wait(emuenv.kernel, emuenv.mem, export_name, thread_id, condId, pTimeout, SyncWeight::Heavy, true);
}

EXPORT(SceInt32, _sceKernelWaitEvent, SceUID event_id, SceUInt32 bit_pattern, SceUInt32 *result_pattern, SceUInt64 *user_data, SceUInt32 *timeout) {
    TRACY_FUNC(_sceKernelWaitEvent, event_id, bit_pattern, result_pattern, user_data, timeout);
    return simple_event_waitorpoll(emuenv.kernel, export_name, thread_id, event_id, bit_pattern, result_pattern, user_data, timeout, true, false);
}

EXPORT(SceInt32, _sceKernelWaitEventCB, SceUID event_id, SceUInt32 bit_pattern, SceUInt32 *result_pattern, SceUInt64 *user_data, SceUInt32 *timeout) {
    TRACY_FUNC(_sceKernelWaitEventCB, event_id, bit_pattern, result_pattern, user_data, timeout);
    emuenv.kernel.get_thread(thread_id)->process_callbacks();
    return simple_event_waitorpoll(emuenv.kernel, export_name, thread_id, event_id, bit_pattern, result_pattern, user_data, timeout, true, true);
}

EXPORT(SceInt32, _sceKernelWaitEventFlag, SceUID evfId, SceUInt32 bitPattern, SceUInt32 waitMode, SceUInt32 *pResultPat, SceUInt32 *pTimeout) {
    TRACY_FUNC(_sceKernelWaitEventFlag, evfId, bitPattern, waitMode, pResultPat, pTimeout);
    return eventflag_wait(emuenv.kernel, export_name, thread_id, evfId, bitPattern, waitMode, pResultPat, pTimeout, false);
}

EXPORT(SceInt32, _sceKernelWaitEventFlagCB, SceUID evfId, SceUInt32 bitPattern, SceUInt32 waitMode, SceUInt32 *pResultPat, SceUInt32 *pTimeout) {
    TRACY_FUNC(_sceKernelWaitEventFlagCB, evfId, bitPattern, waitMode, pResultPat, pTimeout);
    emuenv.kernel.get_thread(thread_id)->process_callbacks();
    return eventflag_wait(emuenv.kernel, export_name, thread_id, evfId, bitPattern, waitMode, pResultPat, pTimeout, true);
}

EXPORT(int, _sceKernelWaitException) {
    TRACY_FUNC(_sceKernelWaitException);
    return UNIMPLEMENTED();
}

EXPORT(int, _sceKernelWaitExceptionCB) {
    TRACY_FUNC(_sceKernelWaitExceptionCB);
    return UNIMPLEMENTED();
}

EXPORT(int, _sceKernelWaitLwCond, Ptr<SceKernelLwCondWork> workarea, SceUInt32 *timeout) {
    TRACY_FUNC(_sceKernelWaitLwCond, workarea, timeout);
    const auto cond_id = workarea.get(emuenv.mem)->uid;
    return condvar_wait(emuenv.kernel, emuenv.mem, export_name, thread_id, cond_id, timeout, SyncWeight::Light, false);
}

EXPORT(SceInt32, _sceKernelWaitLwCondCB, Ptr<SceKernelLwCondWork> pWork, SceUInt32 *pTimeout) {
    TRACY_FUNC(_sceKernelWaitLwCondCB, pWork, pTimeout);
    emuenv.kernel.get_thread(thread_id)->process_callbacks();
    const auto cond_id = pWork.get(emuenv.mem)->uid;
    return condvar_wait(emuenv.kernel, emuenv.mem, export_name, thread_id, cond_id, pTimeout, SyncWeight::Light, true);
}

EXPORT(int, _sceKernelWaitMultipleEvents) {
    TRACY_FUNC(_sceKernelWaitMultipleEvents);
    return UNIMPLEMENTED();
}

EXPORT(int, _sceKernelWaitMultipleEventsCB) {
    TRACY_FUNC(_sceKernelWaitMultipleEventsCB);
    return UNIMPLEMENTED();
}

EXPORT(SceInt32, _sceKernelWaitSema, SceUID semaId, SceInt32 needCount, SceUInt32 *pTimeout) {
    TRACY_FUNC(_sceKernelWaitSema, semaId, needCount, pTimeout);
    return semaphore_wait(emuenv.kernel, export_name, thread_id, semaId, needCount, pTimeout, false);
}

EXPORT(SceInt32, _sceKernelWaitSemaCB, SceUID semaId, SceInt32 needCount, SceUInt32 *pTimeout) {
    TRACY_FUNC(_sceKernelWaitSemaCB, semaId, needCount, pTimeout);
    emuenv.kernel.get_thread(thread_id)->process_callbacks();
    return semaphore_wait(emuenv.kernel, export_name, thread_id, semaId, needCount, pTimeout, true);
}

EXPORT(int, _sceKernelWaitSignal, uint32_t unknown, uint32_t delay, uint32_t timeout) {
    TRACY_FUNC(_sceKernelWaitSignal, unknown, delay, timeout);
    // The `delay`/`timeout` arguments are not interpreted (their meaning is unproven): the wait lasts
    // until sceKernelSendSignal targets this thread.
    const auto thread = emuenv.kernel.get_thread(thread_id);
    return guest_result(thread->wait_for_signal(false));
}

EXPORT(int, _sceKernelWaitSignalCB, uint32_t unknown, uint32_t delay, uint32_t timeout) {
    TRACY_FUNC(_sceKernelWaitSignalCB, unknown, delay, timeout);
    // See _sceKernelWaitSignal: arguments not interpreted.
    const auto thread = emuenv.kernel.get_thread(thread_id);
    thread->process_callbacks();
    return guest_result(thread->wait_for_signal(true));
}

EXPORT(int, _sceKernelWaitThreadEnd, SceUID thid, int *stat, SceUInt *timeout) {
    TRACY_FUNC(_sceKernelWaitThreadEnd, thid, stat, timeout);
    auto waiter = emuenv.kernel.get_thread(thread_id);
    auto target = emuenv.kernel.get_thread(thid);
    if (!target || target->is_gone()) {
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);
    }
    if (target == waiter)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_THREAD_ID);
    return guest_result(target->wait_for_thread_end(waiter, stat, false, timeout));
}

EXPORT(int, _sceKernelWaitThreadEndCB, SceUID thid, int *stat, SceUInt *timeout) {
    TRACY_FUNC(_sceKernelWaitThreadEndCB, thid, stat, timeout);
    auto waiter = emuenv.kernel.get_thread(thread_id);
    waiter->process_callbacks();
    auto target = emuenv.kernel.get_thread(thid);
    if (!target || target->is_gone()) {
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);
    }
    if (target == waiter)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_THREAD_ID);
    return guest_result(target->wait_for_thread_end(waiter, stat, true, timeout));
}

EXPORT(SceInt32, sceKernelCancelCallback, SceUID callbackId) {
    TRACY_FUNC(sceKernelCancelCallback, callbackId);
    const CallbackPtr cb = lock_and_find(callbackId, emuenv.kernel.callbacks, emuenv.kernel.mutex);

    if (!cb)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_CALLBACK_ID);
    cb->cancel();

    return SCE_KERNEL_OK;
}

EXPORT(int, sceKernelChangeActiveCpuMask) {
    TRACY_FUNC(sceKernelChangeActiveCpuMask);
    return UNIMPLEMENTED();
}

EXPORT(SceInt32, sceKernelChangeThreadCpuAffinityMask, SceUID thid, SceInt32 affinity_mask) {
    TRACY_FUNC(sceKernelChangeThreadCpuAffinityMask, thid, affinity_mask);
    const ThreadStatePtr thread = emuenv.kernel.get_thread(thid ? thid : thread_id);

    if (!thread)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);

    const SceInt32 old_affinity = told_affinity(emuenv, thread->affinity_mask);

    if (affinity_mask & ~emuenv.kernel.process_cpu_affinity_mask())
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_CPU_AFFINITY_MASK);
    if (affinity_mask && !emuenv.kernel.cores_go_with_priority(thread->priority, affinity_mask, emuenv.kernel.compiled_sdk_version(emuenv.mem)))
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_THREAD_PARAM_COMBINATION);

    thread->set_scheduling(thread->priority, affinity_mask);
    return old_affinity;
}

EXPORT(SceInt32, sceKernelChangeThreadPriority2, SceUID thid, SceInt32 priority) {
    TRACY_FUNC(sceKernelChangeThreadPriority2, thid, priority);
    const ThreadStatePtr thread = emuenv.kernel.get_thread(thid ? thid : thread_id);
    if (!thread)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);

    const SceInt32 old_priority = thread->priority;

    if (priority == SCE_KERNEL_CURRENT_THREAD_PRIORITY) {
        priority = emuenv.kernel.get_thread(thread_id)->priority;
    }

    const auto resolved_priority = emuenv.kernel.resolve_thread_priority(priority);
    if (!resolved_priority || (!emuenv.kernel.is_system_process && *resolved_priority < SCE_KERNEL_HIGHEST_PRIORITY_USER))
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_PRIORITY);
    priority = *resolved_priority;
    // Only for a program that states no version, whatever the cores are (measured, programs twin15 and twin31), or an old SDK.
    if (!emuenv.kernel.is_system_process && (priority <= 127) != (thread->priority <= 127) && emuenv.kernel.compiled_sdk_version(emuenv.mem) <= KernelState::SDK_TIES_CORES_TO_PRIORITY)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_THREAD_PARAM_COMBINATION);

    thread->set_scheduling(priority, thread->affinity_mask);

    return old_priority;
}

EXPORT(SceInt32, sceKernelChangeThreadPriority, SceUID thid, SceInt32 priority) {
    TRACY_FUNC(sceKernelChangeThreadPriority, thid, priority);
    auto err = CALL_EXPORT(sceKernelChangeThreadPriority2, thid, priority);
    if (err < 0)
        return err;

    return SCE_KERNEL_OK;
}

EXPORT(int, sceKernelChangeThreadVfpException, SceInt32 clearMask, SceInt32 setMask) {
    TRACY_FUNC(sceKernelChangeThreadVfpException, clearMask, setMask);
    if (((clearMask | setMask) & 0xf7ffff60) != 0 || (clearMask & setMask) != 0) {
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT);
    }
    const ThreadStatePtr thread = emuenv.kernel.get_thread(thread_id);
    if (!thread)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);
    int &vfp_exception = thread->tls.get_ptr<int>().get(emuenv.mem)[TLS_VFP_EXCEPTION];
    int old_exception = vfp_exception;
    vfp_exception = setMask | (vfp_exception & ~clearMask);
    STUBBED("");
    return old_exception;
}

EXPORT(SceInt32, sceKernelCheckCallback) {
    TRACY_FUNC(sceKernelCheckCallback);
    return emuenv.kernel.get_thread(thread_id)->process_callbacks();
}

// Guest code only ever runs in a thread context that may block, so the status is always "waitable".
EXPORT(int, sceKernelCheckWaitableStatus) {
    TRACY_FUNC(sceKernelCheckWaitableStatus);
    return SCE_KERNEL_OK;
}

EXPORT(SceInt32, sceKernelClearEvent, SceUID event_id, SceUInt32 clear_pattern) {
    TRACY_FUNC(sceKernelClearEvent, event_id, clear_pattern);
    return simple_event_clear(emuenv.kernel, export_name, thread_id, event_id, clear_pattern);
}

EXPORT(SceInt32, sceKernelClearEventFlag, SceUID evfId, SceUInt32 bitPattern) {
    TRACY_FUNC(sceKernelClearEventFlag, evfId, bitPattern);
    return eventflag_clear(emuenv.kernel, export_name, evfId, bitPattern);
}

// sceKernelOpen* hands out the plain uid of the named object and no reference is counted, so a
// close only has to validate the uid.
template <typename Map>
static SceInt32 close_named_object(EmuEnvState &emuenv, const Map &map, SceUID uid, SceInt32 unknown_error) {
    const std::lock_guard<std::mutex> lock(emuenv.kernel.mutex);
    return map.contains(uid) ? SCE_KERNEL_OK : unknown_error;
}

EXPORT(int, sceKernelCloseCond, SceUID condId) {
    TRACY_FUNC(sceKernelCloseCond, condId);
    return close_named_object(emuenv, emuenv.kernel.condvars, condId, SCE_KERNEL_ERROR_UNKNOWN_COND_ID);
}

EXPORT(int, sceKernelCloseEventFlag, SceUID evfId) {
    TRACY_FUNC(sceKernelCloseEventFlag, evfId);
    return close_named_object(emuenv, emuenv.kernel.eventflags, evfId, SCE_KERNEL_ERROR_UNKNOWN_EVF_ID);
}

EXPORT(int, sceKernelCloseMsgPipe, SceUID msgPipeId) {
    TRACY_FUNC(sceKernelCloseMsgPipe, msgPipeId);
    return close_named_object(emuenv, emuenv.kernel.msgpipes, msgPipeId, SCE_KERNEL_ERROR_UNKNOWN_MSG_PIPE_ID);
}

EXPORT(int, sceKernelCloseMutex, SceUID mutexId) {
    TRACY_FUNC(sceKernelCloseMutex, mutexId);
    return close_named_object(emuenv, emuenv.kernel.mutexes, mutexId, SCE_KERNEL_ERROR_UNKNOWN_MUTEX_ID);
}

EXPORT(int, sceKernelCloseMutex_089, SceUID mutexId) {
    TRACY_FUNC(sceKernelCloseMutex_089, mutexId);
    return CALL_EXPORT(sceKernelCloseMutex, mutexId);
}

EXPORT(int, sceKernelCloseRWLock, SceUID rwlockId) {
    TRACY_FUNC(sceKernelCloseRWLock, rwlockId);
    return close_named_object(emuenv, emuenv.kernel.rwlocks, rwlockId, SCE_KERNEL_ERROR_UNKNOWN_RW_LOCK_ID);
}

EXPORT(int, sceKernelCloseSema, SceUID semaId) {
    TRACY_FUNC(sceKernelCloseSema, semaId);
    return close_named_object(emuenv, emuenv.kernel.semaphores, semaId, SCE_KERNEL_ERROR_UNKNOWN_SEMA_ID);
}

EXPORT(int, sceKernelCloseSimpleEvent, SceUID eventId) {
    TRACY_FUNC(sceKernelCloseSimpleEvent, eventId);
    // a timer is also an event object
    if (close_named_object(emuenv, emuenv.kernel.timers, eventId, SCE_KERNEL_ERROR_UNKNOWN_SIMPLE_EVENT_ID) == SCE_KERNEL_OK)
        return SCE_KERNEL_OK;
    return close_named_object(emuenv, emuenv.kernel.simple_events, eventId, SCE_KERNEL_ERROR_UNKNOWN_SIMPLE_EVENT_ID);
}

EXPORT(int, sceKernelCloseTimer, SceUID timerId) {
    TRACY_FUNC(sceKernelCloseTimer, timerId);
    return close_named_object(emuenv, emuenv.kernel.timers, timerId, SCE_KERNEL_ERROR_UNKNOWN_TIMER_ID);
}

EXPORT(SceUID, sceKernelCreateCallback, char *name, SceUInt32 attr, Ptr<SceKernelCallbackFunction> callbackFunc, Ptr<void> pCommon) {
    TRACY_FUNC(sceKernelCreateCallback, name, attr, callbackFunc, pCommon);
    if (attr || !callbackFunc.address())
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ATTR);

    return emuenv.kernel.create_callback(emuenv.kernel.get_thread(thread_id), name, callbackFunc, pCommon);
}

EXPORT(int, sceKernelCreateThreadForUser, const char *name, SceKernelThreadEntry entry, int init_priority, SceKernelCreateThread_opt *options) {
    TRACY_FUNC(sceKernelCreateThreadForUser, name, entry, init_priority, options);
    if (!name)
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_MEMORY_ACCESS);
    if (!entry)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);
    if (init_priority == SCE_KERNEL_CURRENT_THREAD_PRIORITY) {
        if (const auto caller = emuenv.kernel.get_thread(thread_id))
            init_priority = caller->priority;
    }
    const auto priority = emuenv.kernel.resolve_thread_priority(init_priority);
    if (!priority || (!emuenv.kernel.is_system_process && *priority < SCE_KERNEL_HIGHEST_PRIORITY_USER))
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_PRIORITY);
    if (options->stack_size <= 0)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_STACK_SIZE);
    if (!emuenv.kernel.is_system_process && thread_attr::refused(options->attr))
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ATTR);
    if (options->cpu_affinity_mask & ~emuenv.kernel.process_cpu_affinity_mask()) {
#ifndef NDEBUG
        LOG_ERROR("Thread '{}' requested unsupported CPU affinity 0x{:08X}", name, options->cpu_affinity_mask);
#endif
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_CPU_AFFINITY_MASK);
    }
    if (options->cpu_affinity_mask && !emuenv.kernel.cores_go_with_priority(*priority, options->cpu_affinity_mask, emuenv.kernel.compiled_sdk_version(emuenv.mem)))
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_THREAD_PARAM_COMBINATION);

    const ThreadStatePtr thread = emuenv.kernel.create_thread(emuenv.mem, name, entry.cast<void>(), init_priority, options->cpu_affinity_mask, options->stack_size, options->option.get(emuenv.mem));
    if (!thread)
        return RET_ERROR(SCE_KERNEL_ERROR_ERROR);
    return thread->id;
}

static int delay_thread(KernelState &kernel, SceUID thread_id, SceUInt delay_us) {
    if (delay_us == 0)
        return SCE_KERNEL_OK;

    const Deadline deadline = std::chrono::steady_clock::now() + std::chrono::microseconds(kernel_arith::thread_delay_us(delay_us));
    // called by the thread itself
    if (ThreadState *const self = g_tls_guest_thread; self && self->id == thread_id)
        return guest_result(self->delay_until(deadline, false));
    return guest_result(kernel.get_thread(thread_id)->delay_until(deadline, false));
}

static int delay_thread_cb(KernelState &kernel, SceUID thread_id, SceUInt delay_us) {
    if (delay_us == 0)
        return SCE_KERNEL_OK;

    // Time spent in callbacks counts toward the delay
    const Deadline deadline = std::chrono::steady_clock::now() + std::chrono::microseconds(kernel_arith::thread_delay_us(delay_us));
    const ThreadStatePtr thread = kernel.get_thread(thread_id);
    return guest_result(thread->delay_until(deadline, true));
}

// A newer program is told that no time at all is not a time, and goes on at once; an old one gives way (measured, program twin1).
constexpr uint32_t SDK_REFUSES_NO_DELAY = 0x02100000; // not in 2.00, in 2.10

EXPORT(int, sceKernelDelayThread, SceUInt delay) {
    TRACY_FUNC(sceKernelDelayThread, delay);
    if (delay == 0 && emuenv.kernel.compiled_sdk_version(emuenv.mem) >= SDK_REFUSES_NO_DELAY)
        return SCE_KERNEL_ERROR_INVALID_ARGUMENT;
    return delay_thread(emuenv.kernel, thread_id, delay);
}

EXPORT(int, sceKernelDelayThread200, SceUInt delay) {
    TRACY_FUNC(sceKernelDelayThread200, delay);
    if (delay < 201)
        delay = 201;
    return delay_thread(emuenv.kernel, thread_id, delay);
}

EXPORT(int, sceKernelDelayThreadCB, SceUInt delay) {
    TRACY_FUNC(sceKernelDelayThreadCB, delay);
    return delay_thread_cb(emuenv.kernel, thread_id, delay);
}

EXPORT(int, sceKernelDelayThreadCB200, SceUInt delay) {
    TRACY_FUNC(sceKernelDelayThreadCB200, delay);
    if (delay < 201)
        delay = 201;
    return delay_thread_cb(emuenv.kernel, thread_id, delay);
}

EXPORT(int, sceKernelDeleteCallback, SceUID callbackId) {
    TRACY_FUNC(sceKernelDeleteCallback, callbackId);
    if (!emuenv.kernel.delete_callback(callbackId))
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_CALLBACK_ID);
    return 0;
}

EXPORT(int, sceKernelDeleteCond, SceUID condition_variable_id) {
    TRACY_FUNC(sceKernelDeleteCond, condition_variable_id);
    return condvar_delete(emuenv.kernel, export_name, thread_id, condition_variable_id, SyncWeight::Heavy);
}

EXPORT(int, sceKernelDeleteEventFlag, SceUID event_id) {
    TRACY_FUNC(sceKernelDeleteEventFlag, event_id);
    return eventflag_delete(emuenv.kernel, export_name, thread_id, event_id);
}

EXPORT(SceInt32, sceKernelDeleteMsgPipe, SceUID msgPipeId) {
    TRACY_FUNC(sceKernelDeleteMsgPipe, msgPipeId);
    return msgpipe_delete(emuenv.kernel, export_name, thread_id, msgPipeId);
}

EXPORT(int, sceKernelDeleteMutex, SceUID mutexid) {
    TRACY_FUNC(sceKernelDeleteMutex, mutexid);
    return mutex_delete(emuenv.kernel, export_name, thread_id, mutexid, SyncWeight::Heavy);
}

EXPORT(SceInt32, sceKernelDeleteRWLock, SceUID lock_id) {
    TRACY_FUNC(sceKernelDeleteRWLock, lock_id);
    return rwlock_delete(emuenv.kernel, emuenv.mem, export_name, thread_id, lock_id);
}

EXPORT(int, sceKernelDeleteSema, SceUID semaid) {
    TRACY_FUNC(sceKernelDeleteSema, semaid);
    return semaphore_delete(emuenv.kernel, export_name, thread_id, semaid);
}

EXPORT(int, sceKernelDeleteSimpleEvent, SceUID event_id) {
    TRACY_FUNC(sceKernelDeleteSimpleEvent, event_id);
    return simple_event_delete(emuenv.kernel, export_name, thread_id, event_id);
}

EXPORT(int, sceKernelDeleteThread, SceUID thid) {
    TRACY_FUNC(sceKernelDeleteThread, thid);
    const ThreadStatePtr thread = emuenv.kernel.get_thread(thid);
    if (!thread || thread->is_gone())
        return SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID;
    if (thread->status != ThreadStatus::dormant) {
        return SCE_KERNEL_ERROR_NOT_DORMANT;
    }
    thread->exit_delete(false);
    return 0;
}

EXPORT(int, sceKernelDeleteTimer, SceUID timer_handle) {
    TRACY_FUNC(sceKernelDeleteTimer, timer_handle);
    return timer_delete(emuenv.kernel, export_name, timer_handle);
}

EXPORT(int, sceKernelExitDeleteThread, int status) {
    TRACY_FUNC(sceKernelExitDeleteThread, status);
    const ThreadStatePtr thread = emuenv.kernel.get_thread(thread_id);
    // Record the exit status for sceKernelWaitThreadEnd, then delete
    thread->exit(status);
    thread->exit_delete();

    return status;
}

EXPORT(SceInt32, sceKernelGetCallbackCount, SceUID callbackId) {
    TRACY_FUNC(sceKernelGetCallbackCount, callbackId);
    const CallbackPtr cb = lock_and_find(callbackId, emuenv.kernel.callbacks, emuenv.kernel.mutex);

    if (!cb)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_CALLBACK_ID);

    return cb->get_num_notifications();
}

EXPORT(int, sceKernelGetMsgPipeCreatorId) {
    TRACY_FUNC(sceKernelGetMsgPipeCreatorId);
    return UNIMPLEMENTED();
}

EXPORT(int, sceKernelGetProcessId) {
    TRACY_FUNC(sceKernelGetProcessId);
    // One emulated user process: the native-library host reports the same id 1 for the running app (sceAppMgrGetStatusByName).
    return 1;
}

EXPORT(uint64_t, sceKernelGetSystemTimeWide) {
    TRACY_FUNC(sceKernelGetSystemTimeWide);
    return get_current_time();
}

EXPORT(SceInt32, sceKernelGetThreadCpuAffinityMask, SceUID thid) {
    TRACY_FUNC(sceKernelGetThreadCpuAffinityMask, thid);
    return CALL_EXPORT(_sceKernelGetThreadCpuAffinityMask, thid);
}

EXPORT(int, sceKernelGetThreadStackFreeSize, SceUID thid) {
    TRACY_FUNC(sceKernelGetThreadStackFreeSize, thid);
    const ThreadStatePtr thread = emuenv.kernel.get_thread(thid ? thid : thread_id);
    if (!thread)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);
    if (!thread->cpu)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_CONTEXT);
    return static_cast<int>(kernel_arith::stack_free_size(thread->stack.get(), static_cast<std::uint32_t>(thread->stack_size), read_sp(*thread->cpu)));
}

EXPORT(Ptr<void>, sceKernelGetThreadTLSAddr, SceUID thid, int key) {
    TRACY_FUNC(sceKernelGetThreadTLSAddr, thid, key);
    return emuenv.kernel.get_thread_tls_addr(emuenv.mem, thid, key);
}

EXPORT(SceInt32, sceKernelGetThreadmgrUIDClass, SceUID uid) {
    TRACY_FUNC(sceKernelGetThreadmgrUIDClass, uid);
    return get_threadmgr_uid_class(emuenv.kernel, uid);
}

EXPORT(uint64_t, sceKernelGetTimerBaseWide, SceUID timer_handle) {
    TRACY_FUNC(sceKernelGetTimerBaseWide, timer_handle);
    const TimerPtr timer_info = lock_and_find(timer_handle, emuenv.kernel.timers, emuenv.kernel.mutex);

    auto object_lock = timer_info ? timer_info->lock() : std::unique_lock<std::mutex>();
    if (!object_lock)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_TIMER_ID);

    return timer_info->time;
}

EXPORT(uint64_t, sceKernelGetTimerTimeWide, SceUID timer_handle) {
    TRACY_FUNC(sceKernelGetTimerTimeWide, timer_handle);
    const TimerPtr timer_info = lock_and_find(timer_handle, emuenv.kernel.timers, emuenv.kernel.mutex);

    auto object_lock = timer_info ? timer_info->lock() : std::unique_lock<std::mutex>();
    if (!object_lock)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_TIMER_ID);

    return timer_info->elapsed_time_at(get_current_time());
}

EXPORT(SceInt32, sceKernelNotifyCallback, SceUID callbackId, SceInt32 notifyArg) {
    TRACY_FUNC(sceKernelNotifyCallback, callbackId, notifyArg);
    const CallbackPtr cb = lock_and_find(callbackId, emuenv.kernel.callbacks, emuenv.kernel.mutex);
    if (!cb)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_CALLBACK_ID);

    cb->direct_notify(notifyArg);

    return SCE_KERNEL_OK;
}

// Looks a named object up in one of the kernel uid maps (same rules as the *_find helpers).
template <typename Map>
static SceUID open_named_object(EmuEnvState &emuenv, const Map &map, const char *export_name, const char *name) {
    if (!name)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);
    if (strlen(name) > KERNELOBJECT_MAX_NAME_LENGTH)
        return RET_ERROR(SCE_KERNEL_ERROR_UID_NAME_TOO_LONG);

    const std::lock_guard<std::mutex> lock(emuenv.kernel.mutex);
    const auto it = std::find_if(map.begin(), map.end(), [=](const auto &object) {
        return can_be_opened(object.second->attr) && strncmp(object.second->name, name, KERNELOBJECT_MAX_NAME_LENGTH) == 0;
    });
    if (it == map.end())
        return RET_ERROR(SCE_KERNEL_ERROR_UID_CANNOT_FIND_BY_NAME);
    return it->first;
}

EXPORT(SceUID, sceKernelOpenCond, const char *pName) {
    TRACY_FUNC(sceKernelOpenCond, pName);
    return open_named_object(emuenv, emuenv.kernel.condvars, export_name, pName);
}

EXPORT(SceUID, sceKernelOpenEventFlag, const char *pName) {
    TRACY_FUNC(sceKernelOpenEventFlag, pName);
    return eventflag_find(emuenv.kernel, export_name, pName);
}

EXPORT(SceUID, sceKernelOpenMsgPipe, const char *pName) {
    TRACY_FUNC(sceKernelOpenMsgPipe, pName);
    return msgpipe_find(emuenv.kernel, export_name, pName);
}

EXPORT(SceUID, sceKernelOpenMutex, const char *pName) {
    TRACY_FUNC(sceKernelOpenMutex, pName);
    return mutex_find(emuenv.kernel, export_name, pName);
}

EXPORT(SceUID, sceKernelOpenMutex_089, const char *pName) {
    TRACY_FUNC(sceKernelOpenMutex_089, pName);
    return CALL_EXPORT(sceKernelOpenMutex, pName);
}

EXPORT(SceUID, sceKernelOpenRWLock, const char *pName) {
    TRACY_FUNC(sceKernelOpenRWLock, pName);
    return open_named_object(emuenv, emuenv.kernel.rwlocks, export_name, pName);
}

EXPORT(SceUID, sceKernelOpenSema, const char *pName) {
    TRACY_FUNC(sceKernelOpenSema, pName);
    return semaphore_find(emuenv.kernel, export_name, pName);
}

EXPORT(SceUID, sceKernelOpenSimpleEvent, const char *pName) {
    TRACY_FUNC(sceKernelOpenSimpleEvent, pName);
    return simple_event_find(emuenv.kernel, export_name, pName);
}

EXPORT(SceUID, sceKernelOpenTimer, const char *pName) {
    TRACY_FUNC(sceKernelOpenTimer, pName);
    return timer_find(emuenv.kernel, export_name, pName);
}

EXPORT(int, sceKernelPollSema, SceUID semaid, int32_t needCount) {
    TRACY_FUNC(sceKernelPollSema, semaid, needCount);
    const SemaphorePtr semaphore = lock_and_find(semaid, emuenv.kernel.semaphores, emuenv.kernel.mutex);
    if (!semaphore) {
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_SEMA_ID);
    }
    auto semaphore_lock = semaphore->lock();
    if (!semaphore_lock)
        return SCE_KERNEL_ERROR_UNKNOWN_SEMA_ID;
    if (needCount <= 0 || needCount > semaphore->max)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_COUNT);
    // it does not pass those who wait already (measured, program twin6)
    if (semaphore->val < needCount || !semaphore->can_take(needCount, emuenv.kernel.get_thread(thread_id)->priority)) {
        return SCE_KERNEL_ERROR_SEMA_ZERO;
    }
    semaphore->val -= needCount;
    return SCE_KERNEL_OK;
}

EXPORT(SceInt32, sceKernelPulseEvent, SceUID event_id, SceUInt32 set_pattern, SceUInt64 user_data) {
    TRACY_FUNC(sceKernelPulseEvent, event_id, set_pattern, user_data);
    return simple_event_setorpulse(emuenv.kernel, export_name, thread_id, event_id, set_pattern, user_data, false);
}

EXPORT(int, sceKernelRegisterCallbackToEvent) {
    TRACY_FUNC(sceKernelRegisterCallbackToEvent);
    return UNIMPLEMENTED();
}

EXPORT(int, sceKernelResumeThreadForVM, SceUID threadId) {
    TRACY_FUNC(sceKernelResumeThreadForVM, threadId);

    const ThreadStatePtr thread = emuenv.kernel.get_thread(threadId);
    if (!thread)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);

    thread->resume_if_suspended();

    return 0;
}

EXPORT(int, sceKernelSendSignal, SceUID target_thread_id) {
    TRACY_FUNC(sceKernelSendSignal, target_thread_id);
    // One pending signal per thread; a second send before it was consumed fails with ALREADY_SENT.
    const auto thread = emuenv.kernel.get_thread(target_thread_id);
    if (!thread)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);
    return thread->send_signal();
}

EXPORT(SceInt32, sceKernelSetEvent, SceUID event_id, SceUInt32 set_pattern, SceUInt64 user_data) {
    TRACY_FUNC(sceKernelSetEvent, event_id, set_pattern, user_data);
    return simple_event_setorpulse(emuenv.kernel, export_name, thread_id, event_id, set_pattern, user_data, true);
}

EXPORT(SceInt32, sceKernelSetEventFlag, SceUID evfId, SceUInt32 bitPattern) {
    TRACY_FUNC(sceKernelSetEventFlag, evfId, bitPattern);
    return eventflag_set(emuenv.kernel, export_name, thread_id, evfId, bitPattern);
}

EXPORT(int, sceKernelSetTimerTimeWide, SceUID timer_handle, SceUInt64 time) {
    TRACY_FUNC(sceKernelSetTimerTimeWide, timer_handle, time);
    const TimerPtr timer_info = lock_and_find(timer_handle, emuenv.kernel.timers, emuenv.kernel.mutex);
    auto object_lock = timer_info ? timer_info->lock() : std::unique_lock<std::mutex>();
    if (!object_lock)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_TIMER_ID);

    auto oldTime = timer_info->time;
    timer_info->time = time;

    return oldTime;
}

EXPORT(int, sceKernelSignalCond, SceUID condid) {
    TRACY_FUNC(sceKernelSignalCond, condid);
    return condvar_signal(emuenv.kernel, export_name, thread_id, condid,
        Condvar::SignalTarget(Condvar::SignalTarget::Type::Any), SyncWeight::Heavy);
}

EXPORT(int, sceKernelSignalCondAll, SceUID condid) {
    TRACY_FUNC(sceKernelSignalCondAll, condid);
    return condvar_signal(emuenv.kernel, export_name, thread_id, condid,
        Condvar::SignalTarget(Condvar::SignalTarget::Type::All), SyncWeight::Heavy);
}

EXPORT(int, sceKernelSignalCondTo, SceUID condid, SceUID thread_target) {
    TRACY_FUNC(sceKernelSignalCondTo, condid, thread_target);
    return condvar_signal(emuenv.kernel, export_name, thread_id, condid,
        Condvar::SignalTarget(Condvar::SignalTarget::Type::Specific, thread_target), SyncWeight::Heavy);
}

// A program that states no version, or an old one, may take from a semaphore by signalling a negative number (measured, program twin1).
constexpr uint32_t SDK_REFUSES_NEGATIVE_SIGNALS = 0x02000000; // not in 1.80, in 2.00

EXPORT(int, sceKernelSignalSema, SceUID semaid, int signal) {
    TRACY_FUNC(sceKernelSignalSema, semaid, signal);
    const bool takes_negative = signal >= 0 || emuenv.kernel.compiled_sdk_version(emuenv.mem) < SDK_REFUSES_NEGATIVE_SIGNALS;
    return semaphore_signal(emuenv.kernel, export_name, thread_id, semaid, signal, takes_negative);
}

EXPORT(int, sceKernelStartTimer, SceUID timer_handle) {
    TRACY_FUNC(sceKernelStartTimer, timer_handle);
    return timer_start(emuenv.kernel, export_name, thread_id, timer_handle);
}

EXPORT(int, sceKernelStopTimer, SceUID timer_handle) {
    TRACY_FUNC(sceKernelStopTimer, timer_handle);
    return timer_stop(emuenv.kernel, export_name, thread_id, timer_handle);
}

EXPORT(int, sceKernelSuspendThreadForVM, SceUID threadId) {
    TRACY_FUNC(sceKernelSuspendThreadForVM, threadId);

    const ThreadStatePtr thread = emuenv.kernel.get_thread(threadId);
    if (!thread)
        return RET_ERROR(SCE_KERNEL_ERROR_UNKNOWN_THREAD_ID);

    if (threadId == thread_id) {
        thread->suspend();
        return 0;
    }

    thread->suspend_and_wait();

    return 0;
}

EXPORT(int, sceKernelTryLockMutex, SceUID mutexid, int lock_count) {
    TRACY_FUNC(sceKernelTryLockMutex, mutexid, lock_count);
    return mutex_try_lock(emuenv.kernel, emuenv.mem, export_name, thread_id, mutexid, lock_count, SyncWeight::Heavy);
}

EXPORT(int, sceKernelTryLockReadRWLock, SceUID lock_id) {
    TRACY_FUNC(sceKernelTryLockReadRWLock, lock_id);
    return rwlock_try_lock(emuenv.kernel, export_name, thread_id, lock_id, false);
}

EXPORT(int, sceKernelTryLockWriteRWLock, SceUID lock_id) {
    TRACY_FUNC(sceKernelTryLockWriteRWLock, lock_id);
    return rwlock_try_lock(emuenv.kernel, export_name, thread_id, lock_id, true);
}

EXPORT(int, sceKernelUnlockMutex, SceUID mutexid, int unlock_count) {
    TRACY_FUNC(sceKernelUnlockMutex, mutexid, unlock_count);
    return mutex_unlock(emuenv.kernel, emuenv.mem, export_name, thread_id, mutexid, unlock_count, SyncWeight::Heavy);
}

EXPORT(int, sceKernelUnlockReadRWLock, SceUID lock_id) {
    TRACY_FUNC(sceKernelUnlockReadRWLock, lock_id);
    return rwlock_unlock(emuenv.kernel, emuenv.mem, export_name, thread_id, lock_id, false);
}

EXPORT(int, sceKernelUnlockWriteRWLock, SceUID lock_id) {
    TRACY_FUNC(sceKernelUnlockWriteRWLock, lock_id);
    return rwlock_unlock(emuenv.kernel, emuenv.mem, export_name, thread_id, lock_id, true);
}

EXPORT(int, sceKernelUnregisterCallbackFromEvent) {
    TRACY_FUNC(sceKernelUnregisterCallbackFromEvent);
    return UNIMPLEMENTED();
}

EXPORT(int, sceKernelUnregisterCallbackFromEventAll) {
    TRACY_FUNC(sceKernelUnregisterCallbackFromEventAll);
    return UNIMPLEMENTED();
}

EXPORT(int, sceKernelUnregisterThreadEventHandler) {
    TRACY_FUNC(sceKernelUnregisterThreadEventHandler);
    return UNIMPLEMENTED();
}

// The firmware 0.89 entry points are assumed to share the signature and behaviour of the current
// ones (provisional: the old variant was not recovered separately).
EXPORT(int, sceKernelWaitThreadEndCB_089, SceUID thid, int *stat, SceUInt *timeout) {
    TRACY_FUNC(sceKernelWaitThreadEndCB_089, thid, stat, timeout);
    return CALL_EXPORT(_sceKernelWaitThreadEndCB, thid, stat, timeout);
}

EXPORT(int, sceKernelWaitThreadEnd_089, SceUID thid, int *stat, SceUInt *timeout) {
    TRACY_FUNC(sceKernelWaitThreadEnd_089, thid, stat, timeout);
    return CALL_EXPORT(_sceKernelWaitThreadEnd, thid, stat, timeout);
}
