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

#include "SceSysmem.h"
#include "SceSysmemForDriver.h"

#include <kernel/state.h>
#include <kernel/types.h>
#include <modules/mem_block_rules.h>
#include <modules/sysmem_state.h>
#include <renderer/commands.h>
#include <renderer/functions.h>

#include <packages/sfo.h>

#include <util/align.h>
#include <util/string_utils.h>

#include <util/tracy.h>
TRACY_MODULE_NAME(SceSysmem);

std::string to_debug_str(const MemState &mem, SceKernelMemBlockType type) {
    switch (type) {
    case SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE: return "SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE";
    case SCE_KERNEL_MEMBLOCK_TYPE_USER_RX: return "SCE_KERNEL_MEMBLOCK_TYPE_USER_RX";
    case SCE_KERNEL_MEMBLOCK_TYPE_USER_RW: return "SCE_KERNEL_MEMBLOCK_TYPE_USER_RW";
    case SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_RW: return "SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_RW";
    case SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW: return "SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW";
    case SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW: return "SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW";
    }
    return std::to_string(type);
}

struct SceKernelAllocMemBlockOpt {
    SceSize size;
    SceUInt32 attr;
    SceSize alignment;
    SceUInt32 uidBaseBlock;
    Ptr<const char> strBaseBlockName;
    int flags;
    int reserved[10];
};
static_assert(sizeof(SceKernelAllocMemBlockOpt) == 0x40); // the game gives this size, another one is refused

struct SceKernelFreeMemorySizeInfo {
    int size; //!< sizeof(SceKernelFreeMemorySizeInfo)
    int size_user; //!< Free memory size for *_USER_RW memory
    int size_cdram; //!< Free memory size for USER_CDRAM_RW memory
    int size_phycont; //!< Free memory size for USER_MAIN_PHYCONT_*_RW memory
};

LIBRARY_INIT(SceSysmem) {
    emuenv.kernel.obj_store.create<SysmemState>();
}

// How much there is of each kind for a program (measured, programs twin12 and twin14)
constexpr uint32_t max_cdram = MiB(112);
constexpr uint32_t max_phycont = MiB(26);

static uint32_t max_user(EmuEnvState &emuenv) {
    // Fetch the "ATTRIBUTE2" key from the SFO file to check for memory expansion mode
    std::string attribute2;
    if (!sfo::get_data_by_key(attribute2, emuenv.sfo_handle, "ATTRIBUTE2")) {
        LOG_WARN_ONCE("ATTRIBUTE2 key not found in SFO data.");
        return MiB(256);
    }
    switch (string_utils::stoi_def(attribute2, 0, "memory expansion mode") & 0x0C) {
    case 0x4: return MiB(256 + 29);
    case 0x8: return MiB(256 + 77);
    case 0xC: return MiB(256 + 109);
    default: return MiB(256);
    }
}

// The answers of the console for a block it does not give (measured, programs twin2, twin12, twin14 and twin30), 0: it does
static uint32_t refuse_mem_block(EmuEnvState &emuenv, const char *name, SceKernelMemBlockType type, SceSize size, const SceKernelAllocMemBlockOpt *opt) {
    if (!name)
        return SCE_KERNEL_ERROR_ILLEGAL_ADDR;
    if (size == 0)
        return SCE_KERNEL_ERROR_INVALID_ARGUMENT;
    if (opt) {
        if (!mem_block_options_size_is_known(opt->size))
            return SCE_KERNEL_ERROR_INVALID_ARGUMENT_SIZE;
        if (opt->attr & ~SCE_KERNEL_ALLOC_MEMBLOCK_ATTR_HAS_ALIGNMENT)
            return SCE_KERNEL_ERROR_INVALID_ARGUMENT;
    }
    uint32_t in_use, most, unit = KiB(4), not_a_unit = SCE_KERNEL_ERROR_ILLEGAL_MEMBLOCK_SIZE, no_more = SCE_KERNEL_ERROR_NO_FREE_PHYSICAL_PAGE;
    const auto state = emuenv.kernel.obj_store.get<SysmemState>();
    const auto guard = std::lock_guard<std::mutex>(state->mutex);
    switch (type) {
    case SCE_KERNEL_MEMBLOCK_TYPE_USER_RX:
    case SCE_KERNEL_MEMBLOCK_TYPE_USER_RW:
    case SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE:
        in_use = state->allocated_user;
        most = max_user(emuenv);
        break;
    case SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW:
        in_use = state->allocated_cdram;
        most = max_cdram;
        unit = KiB(256);
        not_a_unit = no_more = SCE_KERNEL_ERROR_NO_FREE_PHYSICAL_PAGE_CDRAM;
        break;
    case SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_RW:
    case SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW:
        in_use = state->allocated_phycont;
        most = max_phycont;
        unit = MiB(1);
        not_a_unit = SCE_KERNEL_ERROR_INVALID_ARGUMENT;
        break;
    default:
        return SCE_KERNEL_ERROR_ILLEGAL_BLOCK_TYPE;
    }
    if (size & (KiB(4) - 1))
        return SCE_KERNEL_ERROR_ILLEGAL_MEMBLOCK_SIZE;
    if (size & (unit - 1))
        return not_a_unit;
    return in_use > most || size > most - in_use ? no_more : 0;
}

EXPORT(SceUID, sceKernelAllocMemBlock, const char *pName, SceKernelMemBlockType type, SceSize size, SceKernelAllocMemBlockOpt *optp) {
    TRACY_FUNC(sceKernelAllocMemBlock, pName, type, size, optp);

    if (const uint32_t refused = refuse_mem_block(emuenv, pName, type, size, optp))
        return RET_ERROR(refused);

    // Build kernel opts from user opts
    SceKernelAllocMemBlockKernelOpt k_opt = {};
    k_opt.size = sizeof(k_opt);
    if (optp && (optp->attr & SCE_KERNEL_ALLOC_MEMBLOCK_ATTR_HAS_ALIGNMENT)) {
        k_opt.attr |= SCE_KERNEL_ALLOC_MEMBLOCK_ATTR_HAS_ALIGNMENT;
        k_opt.alignment = optp->alignment;
    }

    return CALL_EXPORT(ksceKernelAllocMemBlock, pName, type, size, optp ? &k_opt : nullptr);
}

EXPORT(int, sceKernelAllocMemBlockForVM, const char *pName, SceSize size) {
    TRACY_FUNC(sceKernelAllocMemBlockForVM, pName, size);
    const auto state = emuenv.kernel.obj_store.get<SysmemState>();
    const auto guard = std::lock_guard<std::mutex>(state->mutex);

    MemState &mem = emuenv.mem;

    if (!pName || size < 0x1000 || (size & 0xFFF) != 0 || size > MiB(256)) {
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT);
    }

    const Ptr<void> address(alloc_program(mem, size, pName));
    if (!address) {
        return RET_ERROR(SCE_KERNEL_ERROR_NO_MEMORY);
    }

    const SceUID uid = state->get_next_uid();

    const KernelMemBlockPtr sceKernelMemBlock = std::make_shared<KernelMemBlock>();
    sceKernelMemBlock->mappedBase = address;
    sceKernelMemBlock->mappedSize = size;
    sceKernelMemBlock->size = sizeof(SceKernelMemBlockInfo);
    sceKernelMemBlock->type = SCE_KERNEL_MEMBLOCK_TYPE_USER_RX;
    std::strncpy(sceKernelMemBlock->name, pName, KERNELOBJECT_MAX_NAME_LENGTH);
    state->blocks.emplace(uid, sceKernelMemBlock);
    state->vm_blocks.emplace(uid, sceKernelMemBlock);
    state->allocated_user += size;

    return uid;
}

// Memory for the decoder library (sceVideodecInitLibraryWithUnmapMem): whole megabytes with an address (measured, lab program twin39)
EXPORT(SceUID, sceKernelAllocUnmapMemBlock, const char *pName, SceSize size) {
    TRACY_FUNC(sceKernelAllocUnmapMemBlock, pName, size);
    if (!size)
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT);
    if (size % MiB(1))
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_MEMBLOCK_SIZE);
    return CALL_EXPORT(sceKernelAllocMemBlock, pName, SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, size, nullptr);
}

EXPORT(int, sceKernelCheckModelCapability) {
    TRACY_FUNC(sceKernelCheckModelCapability);
    return UNIMPLEMENTED();
}

EXPORT(int, sceKernelCloseMemBlock) {
    TRACY_FUNC(sceKernelCloseMemBlock);
    return UNIMPLEMENTED();
}

EXPORT(int, sceKernelCloseVMDomain) {
    TRACY_FUNC(sceKernelCloseVMDomain);
    return UNIMPLEMENTED();
}

EXPORT(SceUID, sceKernelFindMemBlockByAddr, Address addr, uint32_t size) {
    TRACY_FUNC(sceKernelFindMemBlockByAddr, addr, size);
    const auto state = emuenv.kernel.obj_store.get<SysmemState>();
    const auto guard = std::lock_guard<std::mutex>(state->mutex);

    if (addr + size < addr)
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT);
    for (const auto &[id, block] : state->blocks) {
        const Address base = block->mappedBase.address();
        if (addr < base || addr - base >= block->mappedSize)
            continue;
        if (size == 0)
            return id;
        // a range is found only when it is the whole block (measured, program twin12)
        if (addr - base + size > block->mappedSize)
            break;
        return size == block->mappedSize ? id : RET_ERROR(SCE_KERNEL_ERROR_ERROR);
    }
    return RET_ERROR(SCE_KERNEL_ERROR_VA2PA_FAULT);
}

EXPORT(int, sceKernelFreeMemBlock, SceUID uid) {
    TRACY_FUNC(sceKernelFreeMemBlock, uid);
    const int result = CALL_EXPORT(ksceKernelFreeMemBlock, uid);
    return result == static_cast<int>(SCE_KERNEL_ERROR_ILLEGAL_BLOCK_ID) ? RET_ERROR(SCE_KERNEL_ERROR_INVALID_UID) : result;
}

EXPORT(int, sceKernelFreeMemBlockForVM, SceUID uid) {
    TRACY_FUNC(sceKernelFreeMemBlockForVM, uid);
    // Complete any pending deferred GPU unmap before decommitting
    if (emuenv.renderer && renderer::has_pending_deferred_unmap(*emuenv.renderer))
        renderer::send_single_command(*emuenv.renderer, nullptr, renderer::CommandOpcode::MemoryUnmapFlush, true, static_cast<uint32_t>(thread_id));

    const auto state = emuenv.kernel.obj_store.get<SysmemState>();
    auto guard = std::unique_lock<std::mutex>(state->mutex);

    const Blocks::const_iterator block = state->vm_blocks.find(uid);
    if (block == state->vm_blocks.end())
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_BLOCK_ID);

    const Address base = block->second->mappedBase.address();
    const uint32_t mapped_size = block->second->mappedSize;
    free(emuenv.mem, base);
    state->allocated_user -= mapped_size;
    state->blocks.erase(uid);
    state->vm_blocks.erase(block);
    guard.unlock();

    // the next block at this address may hold other code (the kernel mutex is taken: not under the sysmem mutex)
    emuenv.kernel.invalidate_jit_cache(base, mapped_size);

    return SCE_KERNEL_OK;
}

EXPORT(int, sceKernelGetFreeMemorySize, SceKernelFreeMemorySizeInfo *info) {
    TRACY_FUNC(sceKernelGetFreeMemorySize, info);

    if (!info || info->size != sizeof(SceKernelFreeMemorySizeInfo))
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT);

    const auto state = emuenv.kernel.obj_store.get<SysmemState>();
    const auto guard = std::lock_guard<std::mutex>(state->mutex);

    // Set the free memory size info
    info->size_cdram = std::max<int>(max_cdram - state->allocated_cdram, 0);
    info->size_user = std::max<int>(max_user(emuenv) - state->allocated_user, 0);
    info->size_phycont = std::max<int>(max_phycont - state->allocated_phycont, 0);

    return 0;
}

EXPORT(int, sceKernelGetMemBlockBase, SceUID uid, Ptr<void> *basep) {
    TRACY_FUNC(sceKernelGetMemBlockBase, uid, basep);
    if (!basep)
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT);
    return CALL_EXPORT(ksceKernelGetMemBlockBase, uid, basep);
}

EXPORT(int, sceKernelGetMemBlockInfoByAddr, Address addr, SceKernelMemBlockInfo *info) {
    TRACY_FUNC(sceKernelGetMemBlockInfoByAddr, addr, info);
    if (!info)
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_MEMORY_ACCESS);
    if (info->size != sizeof(SceKernelMemBlockInfo))
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT);
    const auto state = emuenv.kernel.obj_store.get<SysmemState>();
    const auto guard = std::lock_guard<std::mutex>(state->mutex);
    for (const auto &[_, block_info] : state->blocks) {
        if (block_info->mappedBase.address() <= addr && (block_info->mappedBase.address() + block_info->mappedSize > addr)) {
            memcpy(info, block_info.get(), sizeof(SceKernelMemBlockInfo));
            return SCE_KERNEL_OK;
        }
    }

    return RET_ERROR(SCE_KERNEL_ERROR_VA2PA_FAULT);
}

EXPORT(int, sceKernelGetMemBlockInfoByRange) {
    TRACY_FUNC(sceKernelGetMemBlockInfoByRange);
    return UNIMPLEMENTED();
}

EXPORT(int, sceKernelGetModel) {
    TRACY_FUNC(sceKernelGetModel);
    return emuenv.cfg.current_config.pstv_mode ? SCE_KERNEL_MODEL_VITATV : SCE_KERNEL_MODEL_VITA;
}

EXPORT(int, sceKernelGetModelForCDialog) {
    TRACY_FUNC(sceKernelGetModelForCDialog);
    return emuenv.cfg.current_config.pstv_mode ? SCE_KERNEL_MODEL_VITATV : SCE_KERNEL_MODEL_VITA;
}

EXPORT(int, sceKernelGetSubbudgetInfo) {
    TRACY_FUNC(sceKernelGetSubbudgetInfo);
    return UNIMPLEMENTED();
}

EXPORT(bool, sceKernelIsPSVitaTV) {
    TRACY_FUNC(sceKernelIsPSVitaTV);
    return emuenv.cfg.current_config.pstv_mode;
}

EXPORT(SceUID, sceKernelOpenMemBlock, const char *pName, int flags) {
    TRACY_FUNC(sceKernelOpenMemBlock, pName, flags);
    if (!pName)
        return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_ADDR);
    const auto state = emuenv.kernel.obj_store.get<SysmemState>();
    const std::lock_guard<std::mutex> memblock_lock(state->mutex);

    const auto it = std::find_if(state->blocks.begin(), state->blocks.end(), [=](const auto &block) {
        return strncmp(block.second->name, pName, KERNELOBJECT_MAX_NAME_LENGTH) == 0;
    });

    if (it != state->blocks.end())
        return it->first;

    return RET_ERROR(SCE_KERNEL_ERROR_UID_CANNOT_FIND_BY_NAME);
}

EXPORT(int, sceKernelOpenVMDomain) {
    TRACY_FUNC(sceKernelOpenVMDomain);
    return UNIMPLEMENTED();
}

EXPORT(int, sceKernelSyncVMDomain, SceUID block_uid, Address base, uint32_t size) {
    TRACY_FUNC(sceKernelSyncVMDomain, block_uid, base, size);
    const auto state = emuenv.kernel.obj_store.get<SysmemState>();
    {
        const auto guard = std::lock_guard<std::mutex>(state->mutex);

        const auto it = state->vm_blocks.find(block_uid);
        if (it == state->vm_blocks.end()) {
            return RET_ERROR(SCE_KERNEL_ERROR_ILLEGAL_BLOCK_ID);
        }

        const auto block = it->second;
        const uint32_t block_base_end = block->mappedBase.address() + block->mappedSize;
        const uint32_t base_end = base + size;
        if (block->mappedBase.address() > base_end || base > block_base_end) {
            return RET_ERROR(SCE_KERNEL_ERROR_BLOCK_ERROR);
        }
    }
    // The kernel mutex is taken here, so not under the sysmem mutex.
    emuenv.kernel.invalidate_jit_cache(base, size);

    return 0;
}
