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

#include "io/functions.h"
#include "io/io.h"

#include <boost/filesystem/operations.hpp>
#include <modules/module_parent.h>
#include <modules/guest_code_fixes.h>
#include <modules/gxm_at_once.h>
#include <modules/import_code.h>

#include <cheat/functions.h>
#include <cheat/state.h>
#include <cpu/functions.h>
#if ECV_ORACLE
#include <ecv_hle_trace.h>
#endif
#if ECV_LAB_PROF
#include <ecv_prof.h>
#ifdef __ANDROID__
#include <android/log.h>
#endif
#endif
#include <emuenv/state.h>
#include <io/device.h>
#include <io/state.h>
#include <io/vfs.h>
#include <kernel/load_self.h>
#include <kernel/state.h>
#include <kernel/sync_primitives.h>
#include <kernel/thread/thread_state.h>
#include <module/load_module.h>
#include <nids/functions.h>
#include <packages/license.h>
#include <packages/sce_types.h>
#include <util/find.h>
#include <util/lock_and_find.h>
#include <util/log.h>
#include <util/string_utils.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <iterator>
#include <unordered_set>

#ifndef NDEBUG
static constexpr bool LOG_UNK_NIDS_ALWAYS = false;
#endif

#define LIBRARY(name) extern const LibraryInitFn import_library_init_##name;
#include <modules/library_init_list.inc>
#undef LIBRARY

#define VAR_NID(name, nid) extern const ImportVarFactory import_##name;
#define NID(name, nid) extern const ImportFn import_##name;
#include <nids/nids.inc>
#undef NID
#undef VAR_NID

struct EmuEnvState;

struct NamedImport {
    uint32_t nid;
    const ImportFn *fn;
};

// Every import by its NID. Those are pieces of a hash already, so they are their own place in the table; it is less than half full.
class ImportTable {
public:
    ImportTable() {
        static constexpr NamedImport imports[] = {
#define VAR_NID(name, nid)
#define NID(name, nid) { nid, &import_##name },
#include <nids/nids.inc>
#undef NID
#undef VAR_NID
        };
        static_assert(std::size(imports) < size / 2);
        for (const NamedImport &import : imports) {
            uint32_t at = import.nid % size;
            while (entries[at].fn)
                at = (at + 1) % size;
            entries[at] = import;
        }
    }
    const ImportFn *find(uint32_t nid) const {
        for (uint32_t at = nid % size; entries[at].fn; at = (at + 1) % size) {
            if (entries[at].nid == nid)
                return entries[at].fn;
        }
        return nullptr;
    }

private:
    static constexpr uint32_t size = 1u << 14;
    std::array<NamedImport, size> entries{};
};

static const ImportFn *resolve_import(uint32_t nid) {
    static const ImportTable table;
    return table.find(nid);
}

bool has_hle_implementation(uint32_t nid) {
    return resolve_import(nid) != nullptr;
}

struct VarExport {
    uint32_t nid;
    ImportVarFactory factory;
};

void init_exported_vars(EmuEnvState &emuenv) {
    const auto var_exports = std::to_array<VarExport>({
#define NID(name, nid)
#define VAR_NID(name, nid) \
    {                      \
        nid,               \
        import_##name      \
    },
#include <nids/nids.inc>
#undef VAR_NID
#undef NID
    });

    for (const auto &var : var_exports) {
        auto addr = var.factory(emuenv);
        emuenv.kernel.export_nids.emplace(var.nid, addr);
    }
}

Ptr<void> create_vtable(const std::vector<uint32_t> &nids, MemState &mem) {
    // we need 4 bytes for the function pointer and 12 bytes for the syscall
    const uint32_t vtable_size = nids.size() * 4 * sizeof(uint32_t);
    Ptr<void> vtable = Ptr<void>(alloc(mem, vtable_size, "vtable"));
    uint32_t *function_pointer = vtable.cast<uint32_t>().get(mem);
    uint32_t *function_svc = function_pointer + nids.size();
    uint32_t function_location = vtable.address() + nids.size() * sizeof(uint32_t);
    for (uint32_t nid : nids) {
        *function_pointer = function_location;
        // encode svc call
        function_svc[0] = 0xef000000; // svc #0 - Call our interrupt hook.
        function_svc[1] = 0xe1a0f00e; // mov pc, lr - Return to the caller.
        function_svc[2] = nid; // Our interrupt hook will read this.

        function_pointer++;
        function_svc += 3;
        function_location += 3 * sizeof(uint32_t);
    }
    return vtable;
}

Ptr<void> get_client_vtable(KernelState &kernel, MemState &mem) {
    if (!kernel.client_vtable) {
        kernel.client_vtable = create_vtable({
                                                 0x101C93F8, // destroy
                                                 0xA22C3E01, // connect
                                                 0xEC73331C, // disconnect
                                                 0xD484D36D, // terminateConnection
                                                 0x28BD5F19, // invokeSyncMethod
                                                 0x73C72FBB, // invokeSyncMethod
                                                 0xAFD10F3B, // invokeAsyncMethod
                                                 0x387AFA3F, // invokeAsyncMethod
                                                 0xF8C2B8BA, // tryGetResult
                                                 0x4EBB01A2, // tryGetResult
                                                 0x8FF23C3C, // pollEventFlag
                                                 0x45C32034, // waitEventFlag
                                                 0x004F48ED, // getUserData
                                                 0xA3E650B0, // getMsg
                                                 0x60EFADE7, // tryGetMsg
                                                 0xA5AA193C, // ~Client
                                             },
            mem);
    }

    return kernel.client_vtable;
}

#ifndef NDEBUG
static void log_import_call(char emulation_level, uint32_t nid, SceUID thread_id, const std::unordered_set<uint32_t> &nid_blacklist, Address lr) {
    if (!nid_blacklist.contains(nid)) {
        const char *const name = import_name(nid);
        LOG_TRACE("[{}LE] TID: {:<3} FUNC: {} {} at {}", emulation_level, thread_id, log_hex(nid), name, log_hex(lr));
    }
}
#endif

#if ECV_LAB_PROF && defined(__ANDROID__)
// Every pair of function and error once, with who got it: the game or a module of the firmware. A build that suddenly gives an error it never gave
// before is found by comparing two lists, long before somebody sees a game stand still.
static void lab_note_error(EmuEnvState &emuenv, CPUState &cpu, uint32_t nid, uint32_t caller, const std::array<uint32_t, 7> &given) {
    const uint32_t result = read_reg(cpu, 0);
    if (result < 0x80010000 || result > 0x80FFFFFF)
        return;
    static std::array<std::atomic<uint64_t>, 4096> told{};
    const uint64_t key = (static_cast<uint64_t>(nid) << 32) | result;
    uint32_t at = (nid ^ (result * 2654435761u)) % told.size();
    for (uint32_t tries = 0; tries < 64; tries++, at = (at + 1) % told.size()) {
        uint64_t there = told[at].load(std::memory_order_relaxed);
        if (there == key)
            return;
        if (there == 0) {
            if (told[at].compare_exchange_strong(there, key))
                break;
            if (there == key)
                return;
        }
        if (tries == 63)
            return;
    }
    bool firmware = false;
    {
        const std::lock_guard<std::mutex> guard(emuenv.kernel.mutex);
        for (const auto &[uid, module] : emuenv.kernel.loaded_modules) {
            const auto &code = module->info.segments[0];
            if (caller - code.vaddr.address() < code.memsz)
                firmware = !std::string_view(module->info.path).starts_with("app0:");
        }
    }
    __android_log_print(ANDROID_LOG_INFO, "ECVLAB", "given error: %s %08x to %s", import_name(nid), result, firmware ? "firmware" : "game");
    __android_log_print(ANDROID_LOG_INFO, "ECVLAB", "refused call: %s(%08x %08x %08x %08x, %08x %08x %08x) from %08x", import_name(nid), given[0], given[1], given[2], given[3],
        given[4], given[5], given[6], caller);
}
#endif

void call_import(EmuEnvState &emuenv, CPUState &cpu, uint32_t nid, SceUID thread_id) {
#if ECV_LAB_PROF && defined(__ANDROID__)
    const uint32_t lab_caller = read_lr(cpu);
    std::array<uint32_t, 7> lab_given{ read_reg(cpu, 0), read_reg(cpu, 1), read_reg(cpu, 2), read_reg(cpu, 3) };
    if (const Ptr<uint32_t> stack(read_sp(cpu)); (stack.address() & 0xFFF) <= 0x1000 - 12 && stack.valid(emuenv.mem)) // not over the end of the stack
        std::copy_n(stack.get(emuenv.mem), 3, lab_given.begin() + 4);
#endif
#if ECV_ORACLE
    const bool hle_traced = ecv::oracle::hle::enter(emuenv, cpu, nid, thread_id);
#endif
#if ECV_LAB_PROF
    const uint64_t prof_t0 = ecv::oracle::prof::hle_enter(); // 0 unless the lab recorder runs with hle=1
#endif
    // HLE - call our C++ function
#ifndef NDEBUG
    if (emuenv.kernel.debugger.watch_import_calls && spdlog::default_logger_raw()->should_log(spdlog::level::trace)) {
        const std::unordered_set<uint32_t> hle_nid_blacklist = {
            0xB295EB61, // sceKernelGetTLSAddr
            0x46E7BE7B, // sceKernelLockLwMutex
            0x91FA6614, // sceKernelUnlockLwMutex
        };
        auto lr = read_lr(cpu);
        log_import_call('H', nid, thread_id, hle_nid_blacklist, lr);
    }
#endif

    switch (nid) {
    case 0xB110C123: { // sceKernelGetProcessTimeWide
        const uint64_t t = emuenv.kernel.process_time_us();
        write_reg(cpu, 0, static_cast<uint32_t>(t));
        write_reg(cpu, 1, static_cast<uint32_t>(t >> 32));
        break;
    }
    case 0xE9F973B1: // sceKernelGetProcessTimeLow
        write_reg(cpu, 0, static_cast<uint32_t>(emuenv.kernel.process_time_us()));
        break;
    case 0x0FB972F9: // sceKernelGetThreadId
        write_reg(cpu, 0, static_cast<uint32_t>(thread_id));
        break;
    default: {
#ifndef NDEBUG
        if (spdlog::default_logger_raw()->should_log(spdlog::level::err))
            set_last_import_call(nid, read_lr(cpu));
#endif
        const ImportFn *fn = resolve_import(nid);
        if (fn) {
            (*fn)(emuenv, cpu, thread_id);
        } else {
            const ThreadStatePtr thread = emuenv.kernel.get_thread(thread_id);
            // make the function return 0
            write_reg(*thread->cpu, 0, 0);

#ifndef NDEBUG
            if (spdlog::default_logger_raw()->should_log(spdlog::level::err)
                && (!emuenv.missing_nids.contains(nid) || LOG_UNK_NIDS_ALWAYS)) {
                std::string lib_name = "unknown library";
                {
                    const std::lock_guard<std::mutex> guard(emuenv.kernel.export_nids_mutex);
                    const auto lib_it = emuenv.kernel.nid_libraries.find(nid);
                    if (lib_it != emuenv.kernel.nid_libraries.end())
                        lib_name = lib_it->second;
                }
                LOG_ERROR("Import function for NID {} ({}) not found - RETURNING 0 (thread name: {}, thread ID: {}, LR: {})", log_hex(nid), lib_name, thread->name, thread_id, log_hex(read_lr(cpu)));
                if (!LOG_UNK_NIDS_ALWAYS)
                    emuenv.missing_nids.insert(nid);
            }
#endif
        }
        break;
    }
    }
#if ECV_ORACLE
    if (hle_traced)
        ecv::oracle::hle::leave(cpu, nid, thread_id);
#endif
#if ECV_LAB_PROF
    if (prof_t0)
        ecv::oracle::prof::hle_leave(nid, prof_t0);
#endif
#if ECV_LAB_PROF && defined(__ANDROID__)
    lab_note_error(emuenv, cpu, nid, lab_caller, lab_given);
#endif
}

// The imports that run inside the JIT's system call: they read or write registers and memory and return. Never add one that waits,
// runs guest code or changes the thread: those need the run loop. One that computes with floats sets HostFloatMode for that.
// The ones done "at once" or only when "ready" are calls that wait or wake now and then: those times they go the ordinary way.
struct LeafImport {
    uint32_t nid;
    const ImportFn *fn;
    // instead of fn: does it if it can be done at once, else false and nothing has happened
    bool (*at_once)(EmuEnvState &emuenv, CPUState &cpu, ThreadState &thread) = nullptr;
    // with fn: false when the call could wait or run guest code this time (nothing has happened)
    bool (*ready)(EmuEnvState &emuenv, CPUState &cpu) = nullptr;
};

// The most a draw adds: two programs, their uniform buffers, all textures, all vertex streams and itself
static constexpr uint32_t commands_of_a_draw = 2 + 2 * SCE_GXM_REAL_MAX_UNIFORM_BUFFER + 2 * SCE_GXM_MAX_TEXTURE_UNITS + SCE_GXM_MAX_VERTEX_STREAMS + 1;
static constexpr uint32_t commands_of_a_setter = 2;

// r0: the context
template <uint32_t commands>
static bool has_room(EmuEnvState &emuenv, CPUState &cpu) {
    return gxm::commands_fit(emuenv, read_reg(cpu, 0), commands);
}

template <bool vertex>
static bool has_reservation(EmuEnvState &emuenv, CPUState &cpu) {
    return gxm::reservation_fits(emuenv, read_reg(cpu, 0), vertex);
}

// what a wait does when it needs not wait, and a signal nobody waits for
static bool done_at_once(CPUState &cpu) {
    write_reg(cpu, 0, SCE_KERNEL_OK);
    clear_exclusive(cpu);
    return true;
}

// r0: the semaphore or event flag, r1: how many or which bits
template <bool (*operation)(KernelState &, ThreadState &, SceUID, int)>
static bool semaphore_at_once(EmuEnvState &emuenv, CPUState &cpu, ThreadState &thread) {
    return operation(emuenv.kernel, thread, static_cast<SceUID>(read_reg(cpu, 0)), static_cast<int>(read_reg(cpu, 1))) && done_at_once(cpu);
}

template <bool (*operation)(KernelState &, ThreadState &, SceUID, SceUInt32)>
static bool eventflag_at_once(EmuEnvState &emuenv, CPUState &cpu, ThreadState &thread) {
    return operation(emuenv.kernel, thread, static_cast<SceUID>(read_reg(cpu, 0)), read_reg(cpu, 1)) && done_at_once(cpu);
}

// r2: the way of waiting, r3: where the bits go
static bool eventflag_waited_at_once(EmuEnvState &emuenv, CPUState &cpu, ThreadState &thread) {
    return eventflag_wait_at_once(emuenv.kernel, thread, static_cast<SceUID>(read_reg(cpu, 0)), read_reg(cpu, 1), read_reg(cpu, 2),
               Ptr<SceUInt32>(read_reg(cpu, 3)).get(emuenv.mem))
        && done_at_once(cpu);
}

// The ...CB calls run the notified callbacks first
template <bool (*operation)(EmuEnvState &, CPUState &, ThreadState &)>
static bool without_callbacks(EmuEnvState &emuenv, CPUState &cpu, ThreadState &thread) {
    return thread.no_callbacks_to_run() && operation(emuenv, cpu, thread);
}

// r0: the mutex or its work area, r1: how many times
template <SyncWeight weight, bool (*operation)(KernelState &, MemState &, ThreadState &, SceUID, int, SyncWeight)>
static bool mutex_at_once(EmuEnvState &emuenv, CPUState &cpu, ThreadState &thread) {
    SceUID uid = static_cast<SceUID>(read_reg(cpu, 0));
    if constexpr (weight == SyncWeight::Light) {
        const Ptr<const SceKernelLwMutexWork> workarea(read_reg(cpu, 0));
        if (!workarea)
            return false;
        uid = workarea.get(emuenv.mem)->uid;
    }
    if (!operation(emuenv.kernel, emuenv.mem, thread, uid, static_cast<int>(read_reg(cpu, 1)), weight))
        return false;
    return done_at_once(cpu);
}

static const LeafImport leaf_import_table[] = {
#define AT_ONCE(nid, weight, operation) { nid, nullptr, &mutex_at_once<SyncWeight::weight, operation> },
    AT_ONCE(0x46E7BE7B, Light, mutex_lock_at_once) // sceKernelLockLwMutex
    AT_ONCE(0xA7819967, Light, mutex_lock_at_once) // sceKernelLockLwMutex_0
    AT_ONCE(0xA6A2C915, Light, mutex_lock_at_once) // sceKernelTryLockLwMutex
    AT_ONCE(0x9EF798C1, Light, mutex_lock_at_once) // sceKernelTryLockLwMutex_16XX
    AT_ONCE(0x91FA6614, Light, mutex_unlock_at_once) // sceKernelUnlockLwMutex
    AT_ONCE(0x499EA781, Light, mutex_unlock_at_once) // sceKernelUnlockLwMutex_0
    AT_ONCE(0x120AFC8C, Light, mutex_unlock_at_once) // sceKernelUnlockLwMutex2
    AT_ONCE(0x1D8D7945, Heavy, mutex_lock_at_once) // sceKernelLockMutex
    AT_ONCE(0x72FC1F54, Heavy, mutex_lock_at_once) // sceKernelTryLockMutex
    AT_ONCE(0x1A372EC8, Heavy, mutex_unlock_at_once) // sceKernelUnlockMutex
#undef AT_ONCE
#define AT_ONCE(nid, ...) { nid, nullptr, &__VA_ARGS__ },
    AT_ONCE(0x3148C6B6, without_callbacks<&mutex_at_once<SyncWeight::Light, mutex_lock_at_once>>) // sceKernelLockLwMutexCB
    AT_ONCE(0x2BDAA524, without_callbacks<&mutex_at_once<SyncWeight::Heavy, mutex_lock_at_once>>) // sceKernelLockMutexCB
    AT_ONCE(0x0C7B834B, semaphore_at_once<&semaphore_wait_at_once>) // sceKernelWaitSema
    AT_ONCE(0x174692B4, without_callbacks<&semaphore_at_once<&semaphore_wait_at_once>>) // sceKernelWaitSemaCB
    AT_ONCE(0xE6B761D1, semaphore_at_once<&semaphore_signal_at_once>) // sceKernelSignalSema
    AT_ONCE(0x83C0E2AF, eventflag_waited_at_once) // sceKernelWaitEventFlag
    AT_ONCE(0xE737B1DF, without_callbacks<&eventflag_waited_at_once>) // sceKernelWaitEventFlagCB
    AT_ONCE(0x1FBB0FE1, eventflag_waited_at_once) // sceKernelPollEventFlag
    AT_ONCE(0xEC94DFF7, eventflag_at_once<&eventflag_set_at_once>) // sceKernelSetEventFlag
    AT_ONCE(0x4CB87CA7, eventflag_at_once<&eventflag_clear_at_once>) // sceKernelClearEventFlag
#undef AT_ONCE
#define LEAF(name, nid) { nid, &import_##name },
    LEAF(sceKernelGetProcessTime, 0x4C4672BF)
    LEAF(sceKernelGetProcessTimeLow, 0xE9F973B1)
    LEAF(sceKernelGetProcessTimeWide, 0xB110C123)
    LEAF(sceKernelGetTLSAddr, 0xB295EB61)
    LEAF(sceGxmSetUniformDataF, 0x65DD0C84)
    LEAF(sceGxmSetFragmentTexture, 0x29C34DF5)
    LEAF(sceGxmSetFragmentUniformBuffer, 0xEA0FC310)
    LEAF(sceGxmSetVertexStream, 0x895DF2E9)
    LEAF(sceGxmSetVertexTexture, 0x9EB4380F)
    LEAF(sceGxmSetVertexUniformBuffer, 0xC68015E4)
    LEAF(sceGxmPrecomputedFragmentStateSetAllTextures, 0xC383DE39)
    LEAF(sceGxmPrecomputedFragmentStateSetAllUniformBuffers, 0x5A783DC3)
    LEAF(sceGxmPrecomputedFragmentStateSetDefaultUniformBuffer, 0x91236858)
    LEAF(sceGxmPrecomputedFragmentStateSetTexture, 0x29118BF1)
    LEAF(sceGxmPrecomputedFragmentStateSetUniformBuffer, 0xB452F1FB)
    LEAF(sceGxmPrecomputedVertexStateSetAllUniformBuffers, 0x0389861D)
    LEAF(sceGxmPrecomputedVertexStateSetDefaultUniformBuffer, 0x34BF64E3)
    LEAF(sceGxmPrecomputedVertexStateSetTexture, 0x6A29EB06)
    LEAF(sceGxmPrecomputedVertexStateSetUniformBuffer, 0xDBF97ED6)
    LEAF(sceGxmSetFragmentDefaultUniformBuffer, 0xA824EB24)
    LEAF(sceGxmSetVertexDefaultUniformBuffer, 0xC697CAE5)
    LEAF(sceGxmPrecomputedVertexStateSetAllTextures, 0xC40C9127)
    LEAF(sceGxmDepthStencilSurfaceSetBackgroundDepth, 0x32F280F0)
    LEAF(sceGxmDepthStencilSurfaceSetBackgroundMask, 0xF28A688A)
    LEAF(sceGxmDepthStencilSurfaceSetBackgroundStencil, 0xF5D3F3E8)
    LEAF(sceGxmDepthStencilSurfaceSetForceLoadMode, 0x0C44ACD7)
    LEAF(sceGxmDepthStencilSurfaceSetForceStoreMode, 0x12AAA7AF)
    LEAF(sceGxmProgramGetParameter, 0x06FF9151)
    LEAF(sceGxmTextureGetData, 0x5341BD46)
    LEAF(sceGxmTextureGetFormat, 0xE868D2B3)
    LEAF(sceGxmTextureGetGammaMode, 0xF23FCE81)
    LEAF(sceGxmTextureGetHeight, 0x5420A086)
    LEAF(sceGxmTextureGetLodBias, 0x2DE55DA5)
    LEAF(sceGxmTextureGetLodMin, 0xBE524A2C)
    LEAF(sceGxmTextureGetMagFilter, 0xAE7FBB51)
    LEAF(sceGxmTextureGetMinFilter, 0x920666C6)
    LEAF(sceGxmTextureGetMipFilter, 0xCE94CA15)
    LEAF(sceGxmTextureGetMipmapCount, 0xF7B7B1E4)
    LEAF(sceGxmTextureGetMipmapCountUnsafe, 0x4CC42929)
    LEAF(sceGxmTextureGetNormalizeMode, 0x512BB86C)
    LEAF(sceGxmTextureGetPalette, 0x0D189C30)
    LEAF(sceGxmTextureGetStride, 0xB0BD52F3)
    LEAF(sceGxmTextureGetType, 0xF65D4917)
    LEAF(sceGxmTextureGetUAddrMode, 0x2AE22788)
    LEAF(sceGxmTextureGetUAddrModeSafe, 0xC037DA83)
    LEAF(sceGxmTextureGetVAddrMode, 0x46136CA9)
    LEAF(sceGxmTextureGetVAddrModeSafe, 0xD2F0D9C1)
    LEAF(sceGxmTextureGetWidth, 0x126A3EB3)
    LEAF(sceGxmTextureSetData, 0x855814C4)
    LEAF(sceGxmTextureSetFormat, 0xFC943596)
    LEAF(sceGxmTextureSetGammaMode, 0xA6D9F4DA)
    LEAF(sceGxmTextureSetHeight, 0xAEE7FDD1)
    LEAF(sceGxmTextureSetLodBias, 0xB65EE6F7)
    LEAF(sceGxmTextureSetLodMin, 0xB79E43DD)
    LEAF(sceGxmTextureSetMagFilter, 0xFA695FD7)
    LEAF(sceGxmTextureSetMinFilter, 0x416764E3)
    LEAF(sceGxmTextureSetMipFilter, 0x1CA9FE0B)
    LEAF(sceGxmTextureSetMipmapCount, 0xD2DC4643)
    LEAF(sceGxmTextureSetNormalizeMode, 0xCE8DDAD0)
    LEAF(sceGxmTextureSetPalette, 0xDD6AABFA)
    LEAF(sceGxmTextureSetStride, 0x58D0EB0A)
    LEAF(sceGxmTextureSetUAddrMode, 0x4281763E)
    LEAF(sceGxmTextureSetUAddrModeSafe, 0x8699ECF4)
    LEAF(sceGxmTextureSetVAddrMode, 0x126CDAA3)
    LEAF(sceGxmTextureSetVAddrModeSafe, 0xFA22F6CC)
    LEAF(sceGxmTextureSetWidth, 0x2EA178BE)
#undef LEAF
#define COMMANDS(name, nid, ready) { nid, &import_##name, nullptr, ready },
    COMMANDS(sceGxmDraw, 0xBC059AFC, &has_room<commands_of_a_draw>)
    COMMANDS(sceGxmDrawPrecomputed, 0xED3F78B8, &has_room<commands_of_a_draw>)
    COMMANDS(sceGxmSetFragmentProgram, 0xAD2F48D9, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetVertexProgram, 0x31FF8ABD, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetPrecomputedFragmentState, 0xF8952750, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetPrecomputedVertexState, 0xB7626A93, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetCullMode, 0xE1CA72AE, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetTwoSidedEnable, 0x0DE9AEB7, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetFrontDepthFunc, 0x14BD831F, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetBackDepthFunc, 0xB042A4D2, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetFrontDepthWriteEnable, 0xF32CBF34, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetBackDepthWriteEnable, 0xC18B706B, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetFrontDepthBias, 0xAAA97F81, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetBackDepthBias, 0x17B3BF86, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetFrontStencilFunc, 0xB8645A9A, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetBackStencilFunc, 0x1A68C8D2, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetFrontStencilRef, 0x8FA6FE44, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetBackStencilRef, 0x866A0517, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetFrontPolygonMode, 0xFD93209D, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetBackPolygonMode, 0xF66EC6FE, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetFrontFragmentProgramEnable, 0x575958A8, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetBackFragmentProgramEnable, 0xE26B4834, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetFrontPointLineWidth, 0x06752183, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetBackPointLineWidth, 0x8DCB0EDB, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetRegionClip, 0x70C86868, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetFrontVisibilityTestEnable, 0x30459117, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetFrontVisibilityTestIndex, 0x12625C34, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetFrontVisibilityTestOp, 0xD0E3CD9A, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetViewport, 0x3EB3380B, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmSetViewportEnable, 0x814F61EB, &has_room<commands_of_a_setter>)
    COMMANDS(sceGxmReserveVertexDefaultUniformBuffer, 0x97118913, &has_reservation<true>)
    COMMANDS(sceGxmReserveFragmentDefaultUniformBuffer, 0x7B1FABB6, &has_reservation<false>)
#undef COMMANDS
};

static ImportCode import_code(uint32_t nid) {
    ImportCode code{ .body = import_body(nid) };
    if (!code.body) {
        const auto leaf = std::find_if(std::begin(leaf_import_table), std::end(leaf_import_table), [nid](const LeafImport &l) { return l.nid == nid; });
        if (leaf != std::end(leaf_import_table))
            code.leaf = static_cast<int>(leaf - std::begin(leaf_import_table));
    }
    return code;
}

static uint32_t leaf_import_nid(uint32_t leaf) {
    return leaf_import_table[leaf].nid;
}

static bool call_leaf_import(EmuEnvState &emuenv, CPUState &cpu, uint32_t leaf, ThreadState &thread) {
    const LeafImport &import = leaf_import_table[leaf];
    if (import.at_once)
        return import.at_once(emuenv, cpu, thread);
    if (import.ready && !import.ready(emuenv, cpu))
        return false;
    const SceUID thread_id = thread.id;
#if ECV_ORACLE
    const bool hle_traced = ecv::oracle::hle::enter(emuenv, cpu, import.nid, thread_id);
#endif
#if ECV_LAB_PROF
    const uint64_t prof_t0 = ecv::oracle::prof::hle_enter();
#endif
    (*import.fn)(emuenv, cpu, thread_id);
#if ECV_ORACLE
    if (hle_traced)
        ecv::oracle::hle::leave(cpu, import.nid, thread_id);
#endif
#if ECV_LAB_PROF
    if (prof_t0)
        ecv::oracle::prof::hle_leave(import.nid, prof_t0);
#endif
    return true;
}

void init_import_code(EmuEnvState &emuenv, bool enabled) {
    emuenv.kernel.leaf_imports = { &call_leaf_import, &leaf_import_nid, &emuenv };
    set_import_code(enabled ? &import_code : nullptr);
}

struct SceKernelBootimageModules {
    Ptr<const char> path;
    Ptr<const void> data;
    SceSize size;
};

struct SceKernelBootimageInfo {
    SceSize number;
    Ptr<const SceKernelBootimageModules> list;
};

constexpr uint32_t nid_sceKernelBootimageInfo = 0x9C08E88A;

void register_cheat_module(EmuEnvState &emuenv, const SceKernelModuleInfo &info) {
    CheatModule module;
    module.name = std::string(info.module_name, strnlen(info.module_name, sizeof(info.module_name)));
    for (size_t i = 0; i < module.segments.size(); i++) {
        module.segments[i].address = info.segments[i].vaddr.address();
        module.segments[i].size = info.segments[i].memsz;
    }
    cheat::add_module(emuenv.cheat, module);
}

void register_cheat_modules(EmuEnvState &emuenv, const SceKernelModuleInfo &main) {
    register_cheat_module(emuenv, main);
    std::map<SceUID, SceKernelModulePtr> others;
    {
        const std::lock_guard<std::mutex> lock(emuenv.kernel.mutex);
        for (const auto &[uid, module] : emuenv.kernel.loaded_modules)
            if (module && module->info.modid != main.modid)
                others.emplace(uid, module);
    }
    for (const auto &[_, module] : others)
        register_cheat_module(emuenv, module->info);
}

void register_cheat_modules_again(EmuEnvState &emuenv) {
    const std::string first = cheat::start_over(emuenv.cheat);
    SceKernelModulePtr main;
    {
        const std::lock_guard<std::mutex> lock(emuenv.kernel.mutex);
        for (const auto &[_, module] : emuenv.kernel.loaded_modules)
            if (module && first == std::string_view(module->info.module_name, strnlen(module->info.module_name, sizeof(module->info.module_name))) && (!main || module->info.modid < main->info.modid))
                main = module;
    }
    if (main)
        register_cheat_modules(emuenv, main->info);
}

SceUID load_module(EmuEnvState &emuenv, const std::string &module_path) {
    // Check if module is already loaded
    {
        const std::lock_guard<std::mutex> lock(emuenv.kernel.mutex);
        const auto &loaded_modules = emuenv.kernel.loaded_modules;
        auto module_iter = std::find_if(loaded_modules.begin(), loaded_modules.end(), [&](const auto &p) {
            return module_path == p.second->info.path;
        });

        if (module_iter != loaded_modules.end()) {
            return module_iter->first;
        }
    }

    LOG_INFO("Loading module \"{}\"", module_path);
    if (module_path.starts_with("vs0:sys/external/")) {
        // check if module is LLEd or not
        // check only for this path because app modules are always LLEd and os0 modules can be loaded only by developer.
        const auto module_name = fs::path(module_path).stem().string();
        if (!is_lle_module(module_name, emuenv)) {
            LOG_INFO("Module {} is HLE. Skipping load.", module_name);
            const SceKernelModulePtr kernelModuleInfo = std::make_shared<KernelModule>();
            memset(kernelModuleInfo.get(), 0, sizeof(KernelModule));

            auto *sceKernelModuleInfo = &kernelModuleInfo->info;
            sceKernelModuleInfo->size = sizeof(*sceKernelModuleInfo);
            strncpy(sceKernelModuleInfo->path, module_path.c_str(), sizeof(sceKernelModuleInfo->path) - 1);
            // module_name is stubbed.
            strncpy(sceKernelModuleInfo->module_name, module_name.c_str(), 28);

            const SceUID uid = emuenv.kernel.get_next_uid();
            sceKernelModuleInfo->modid = uid;
            {
                const std::lock_guard<std::mutex> lock(emuenv.kernel.mutex);
                emuenv.kernel.loaded_modules[uid] = kernelModuleInfo;
            }
            return uid;
        }
    }

    const auto load_module_data = [&](const void *module_data) -> SceUID {
#ifndef NDEBUG
        // debug tool: flag file <files>/dbg-dump-elfs writes every loaded module, decrypted and relocated, to <files>/elfdumps/<title>
        if (!emuenv.kernel.debugger.dump_elfs && fs::exists(emuenv.log_path / "dbg-dump-elfs"))
            emuenv.kernel.debugger.dump_elfs = true;
#endif
        bool is_program;
        {
            const std::lock_guard<std::mutex> lock(emuenv.kernel.mutex);
            is_program = emuenv.kernel.loaded_modules.empty();
        }
        SceUID module_id = load_self(emuenv.kernel, emuenv.mem, module_data, module_path, emuenv.log_path / "elfdumps" / emuenv.io.title_id,
            is_program ? guest_layout::ModulePlace::Program : guest_layout::place_of_library(module_path));

        if (module_id >= 0) {
            const auto module = lock_and_find(module_id, emuenv.kernel.loaded_modules, emuenv.kernel.mutex);
            apply_guest_code_fixes(emuenv, module->info);
            if (cheat::has_modules(emuenv.cheat)) // the main one is there: this is a module of the running game
                register_cheat_module(emuenv, module->info);
            LOG_INFO("Module {} (at \"{}\") loaded", module->info.module_name, module_path);
        } else {
            LOG_ERROR("Failed to load module {}", module_path);
        }

        return module_id;
    };

    VitaIoDevice device = device::get_device(module_path);
    auto device_for_icase = device;
    fs::path translated_module_path = translate_path(module_path.c_str(), device, emuenv.io.device_paths);
    auto system_path = device::construct_emulated_path(device, translated_module_path, emuenv.vita_fs_path, emuenv.io.redirect_stdio);

    if (module_path.starts_with("os0:kd/")) {
        if (!fs_utils::is_there(system_path)) {
            SceKernelBootimageInfo *bootimage_info = Ptr<SceKernelBootimageInfo>(emuenv.kernel.export_nids[nid_sceKernelBootimageInfo]).get(emuenv.mem);
            if (bootimage_info) {
                for (SceSize i = 0; i < bootimage_info->number; i++) {
                    const SceKernelBootimageModules &module_content = bootimage_info->list.get(emuenv.mem)[i];
                    if (module_content.path && module_content.data && module_content.size > 0) {
                        if (module_content.path.get(emuenv.mem) == module_path) {
                            // Load the module from the boot image
                            return load_module_data(module_content.data.get(emuenv.mem));
                        }
                    }
                }
            }
        }
    }

    const auto over = emuenv.io.overlay ? emuenv.io.overlay->instead_of(system_path) : fs::path{};
    if (over.empty() && emuenv.io.case_isens_find_enabled && !fs_utils::is_there(system_path)) {
        // Attempt a case-insensitive file search.
        const auto original_translated_module_path = translated_module_path;
        const auto cached_path = find_in_cache(emuenv.io, string_utils::tolower(translated_module_path.string()));
        if (!cached_path.empty()) {
            translated_module_path = cached_path;
            LOG_TRACE("Found cached filepath at {}", translated_module_path);
        } else {
            const bool path_found = find_case_isens_path(emuenv.io, device_for_icase, translated_module_path, system_path);
            translated_module_path = find_in_cache(emuenv.io, string_utils::tolower(system_path.string()));
            if (!translated_module_path.empty() && path_found) {
                LOG_TRACE("Found file on case-sensitive filesystem at {}", translated_module_path);
                translated_module_path = translated_module_path.string().substr(emuenv.vita_fs_path.string().length());
                translated_module_path = translated_module_path.string().substr(translated_module_path.string().find('/') + 1);
            } else {
                LOG_ERROR("Missing file at {} (target path: {})", original_translated_module_path.string(), module_path);
                return SCE_ERROR_ERRNO_ENOENT;
            }
        }
    }

    vfs::FileBuffer module_buffer;
    bool res;
    if (!over.empty())
        res = fs_utils::read_data(over, module_buffer);
    else if (device == VitaIoDevice::app0)
        res = vfs::read_app_file(module_buffer, emuenv.vita_fs_path, emuenv.io.app_path, translated_module_path);
    else
        res = vfs::read_file(device, module_buffer, emuenv.vita_fs_path, translated_module_path);
    if (!res) {
        LOG_ERROR("Failed to read module file {}", module_path);
        return SCE_ERROR_ERRNO_ENOENT;
    }

    // Decrypt module file if necessary
    module_buffer = decrypt_fself(module_buffer, emuenv.license.rif[emuenv.io.title_id].key);
    if (module_buffer.empty()) {
        LOG_ERROR("Failed to decrypt module file {}", module_path);
        return SCE_ERROR_ERRNO_ENOENT;
    }

    return load_module_data(module_buffer.data());
}

int unload_module(EmuEnvState &emuenv, SceUID module_id) {
    const auto module = lock_and_find(module_id, emuenv.kernel.loaded_modules, emuenv.kernel.mutex);
    if (!module) {
        const char *export_name = __FUNCTION__;
        return RET_ERROR(SCE_KERNEL_ERROR_MODULEMGR_NO_MOD);
    }
    LOG_INFO("Unloading module {} ({})", module_id, module->info.module_name);
    if (module->info.segments[0].memsz == 0) {
        LOG_WARN("Module {} has no segments, skipping unload", module->info.module_name);
        {
            const std::lock_guard<std::mutex> lock(emuenv.kernel.mutex);
            emuenv.kernel.loaded_modules.erase(module->info.modid);
        }
        return 0;
    }
    return unload_self(emuenv.kernel, emuenv.mem, *module);
}

void take_room_of_module(EmuEnvState &emuenv, const SceSysmoduleModuleId module_id) {
    std::vector<Address> taken;
    for (const char *const file : sysmodule_paths[module_id]) {
        if (const guest_layout::SystemModule *const module = guest_layout::find_system_module(file)) {
            for (const uint32_t size : { module->code, module->data })
                if (size)
                    taken.push_back(alloc_program(emuenv.mem, size, file));
        }
    }
    const std::lock_guard<std::mutex> guard(emuenv.kernel.mutex);
    emuenv.kernel.sysmodule_rooms[module_id] = std::move(taken);
}

void give_back_room_of_module(EmuEnvState &emuenv, const SceSysmoduleModuleId module_id) {
    std::vector<Address> taken;
    {
        const std::lock_guard<std::mutex> guard(emuenv.kernel.mutex);
        if (const auto room = emuenv.kernel.sysmodule_rooms.find(module_id); room != emuenv.kernel.sysmodule_rooms.end()) {
            taken = std::move(room->second);
            emuenv.kernel.sysmodule_rooms.erase(room);
        }
    }
    for (const Address address : taken)
        if (address)
            free(emuenv.mem, address);
}

uint32_t start_module(EmuEnvState &emuenv, const SceKernelModuleInfo &module, SceSize args, Ptr<const void> argp) {
    const auto module_start = module.start_entry;
    if (module_start) {
        const auto module_name = module.module_name;

        LOG_DEBUG("Running module_start of library: {} at address {}", module_name, log_hex(module_start.address()));
        SceInt32 priority = SCE_KERNEL_DEFAULT_PRIORITY_USER;
        SceInt32 stack_size = SCE_KERNEL_STACK_SIZE_USER_MAIN;
        SceInt32 affinity = SCE_KERNEL_THREAD_CPU_AFFINITY_MASK_DEFAULT;
        // module_start is always called from new thread
        const ThreadStatePtr module_thread = emuenv.kernel.create_thread(emuenv.mem, module_name, module_start, priority, affinity, stack_size, nullptr, true);

        const uint32_t ret = module_thread->run_guest_function(module_start.address(), args, argp.cast<void>());
        module_thread->exit_delete(false);

        LOG_INFO("Module {} (at \"{}\") module_start returned {}", module_name, module.path, log_hex(ret));
        if (ret != SCE_KERNEL_START_SUCCESS)
            LOG_ERROR("Module {} did not return successfully!", module_name);

        return ret;
    }
    return 0;
}

uint32_t stop_module(EmuEnvState &emuenv, const SceKernelModuleInfo &module, SceSize args, Ptr<const void> argp) {
    const auto module_stop = module.stop_entry;
    if (module_stop) {
        const auto module_name = module.module_name;

        LOG_DEBUG("Running module_stop of library: {} at address {}", module_name, log_hex(module_stop.address()));
        SceInt32 priority = SCE_KERNEL_DEFAULT_PRIORITY_USER;
        SceInt32 stack_size = SCE_KERNEL_STACK_SIZE_USER_MAIN;
        SceInt32 affinity = SCE_KERNEL_THREAD_CPU_AFFINITY_MASK_DEFAULT;
        // module_stop is always called from new thread
        const ThreadStatePtr module_thread = emuenv.kernel.create_thread(emuenv.mem, module_name, module_stop, priority, affinity, stack_size, nullptr, true);

        const uint32_t ret = module_thread->run_guest_function(module_stop.address(), args, argp.cast<void>());
        module_thread->exit_delete(false);

        LOG_INFO("Module {} (at \"{}\") module_stop returned {}", module_name, module.path, log_hex(ret));
        if (ret != SCE_KERNEL_STOP_SUCCESS)
            LOG_ERROR("Module {} did not stop successfully!", module_name);
        return ret;
    }
    return 0;
}

/**
 * \return False on failure, true on success
 */
bool load_sys_module(EmuEnvState &emuenv, SceSysmoduleModuleId module_id) {
    const auto &module_paths = sysmodule_paths[module_id];
    std::vector<SceUID> loaded_uids;
    for (const auto module_filename : module_paths) {
        std::string module_path;
        if (module_id == SCE_SYSMODULE_SMART || module_id == SCE_SYSMODULE_FACE || (module_id == SCE_SYSMODULE_ULT && strcmp(module_filename, "libult") == 0)) {
            module_path = fmt::format("app0:sce_module/{}.suprx", module_filename);
        } else {
            module_path = fmt::format("vs0:sys/external/{}.suprx", module_filename);
        }

        auto loaded_module_uid = load_module(emuenv, module_path);

        if (loaded_module_uid < 0) {
            if (module_id == SCE_SYSMODULE_ULT && loaded_module_uid == SCE_ERROR_ERRNO_ENOENT) {
                module_path = fmt::format("vs0:sys/external/{}.suprx", module_filename);
                loaded_module_uid = load_module(emuenv, module_path);
                if (loaded_module_uid < 0)
                    return false;
            } else
                return false;
        }
        loaded_uids.push_back(loaded_module_uid);
        const auto module = lock_and_find(loaded_module_uid, emuenv.kernel.loaded_modules, emuenv.kernel.mutex);
        start_module(emuenv, module->info);
    }

    std::lock_guard<std::mutex> guard(emuenv.kernel.mutex);
    emuenv.kernel.loaded_sysmodules[module_id] = std::move(loaded_uids);
    return true;
}

int unload_sys_module(EmuEnvState &emuenv, SceSysmoduleModuleId module_id) {
    const char *export_name = __FUNCTION__;

    std::vector<SceUID> loaded_uids;
    {
        std::lock_guard<std::mutex> guard(emuenv.kernel.mutex);
        auto it = emuenv.kernel.loaded_sysmodules.find(module_id);
        if (it == emuenv.kernel.loaded_sysmodules.end())
            return RET_ERROR(SCE_SYSMODULE_ERROR_UNLOADED);
        loaded_uids = std::move(it->second);
        emuenv.kernel.loaded_sysmodules.erase(it);
    }

    // unload the modules in the reverse order they were loaded
    std::reverse(loaded_uids.begin(), loaded_uids.end());

    // first stop everything, then unload
    for (SceUID uid : loaded_uids) {
        const auto module = lock_and_find(uid, emuenv.kernel.loaded_modules, emuenv.kernel.mutex);
        if (!module)
            return RET_ERROR(SCE_SYSMODULE_ERROR_FATAL);

        stop_module(emuenv, module->info);
    }
    for (SceUID uid : loaded_uids) {
        int ret = unload_module(emuenv, uid);
        if (ret < 0)
            return RET_ERROR(SCE_SYSMODULE_ERROR_FATAL);
    }

    return 0;
}

bool load_sys_module_internal_with_arg(EmuEnvState &emuenv, SceSysmoduleInternalModuleId module_id, SceSize args, Ptr<void> argp, int *retcode) {
    LOG_INFO("Loading internal module ID: {}", log_hex(module_id));

    if (!sysmodule_internal_paths.contains(module_id))
        return false;

    const auto &module_paths = sysmodule_internal_paths.at(module_id);

    for (auto module_filename : module_paths) {
        std::string module_path = fmt::format("vs0:sys/external/{}.suprx", module_filename);
        auto loaded_module_uid = load_module(emuenv, module_path);

        if (loaded_module_uid < 0) {
            return false;
        }
        const auto module = lock_and_find(loaded_module_uid, emuenv.kernel.loaded_modules, emuenv.kernel.mutex);
        auto ret = start_module(emuenv, module->info, args, argp);
        if (retcode)
            *retcode = static_cast<int>(ret);
    }
    emuenv.kernel.loaded_internal_sysmodules.push_back(module_id);
    return true;
}

void init_libraries(EmuEnvState &emuenv) {
#define LIBRARY(name) import_library_init_##name(emuenv);
#include <modules/library_init_list.inc>
#undef LIBRARY
}
