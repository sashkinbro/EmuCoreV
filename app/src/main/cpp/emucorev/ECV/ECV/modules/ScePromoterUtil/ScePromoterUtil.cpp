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

#include <module/module.h>

#include <config/state.h>
#include <io/functions.h>
#include <packages/promote.h>
#include <util/log.h>

#include <atomic>
#include <mutex>
#include <thread>

// One promotion at a time (the firmware's promoter is a single service): scePromoterUtilityPromotePkg*
// with sync != 0 blocks the calling thread and answers the result; with sync == 0 it starts the work and
// GetState reports a running promotion (non-zero) until it ends, GetResult answers its result.
namespace {

struct Promoter {
    std::mutex mutex;
    bool inited = false;
    std::atomic<int> state{ 0 }; // 0 idle, 1 promoting
    std::atomic<int> result{ 0 };
    std::thread worker;

    ~Promoter() {
        if (worker.joinable())
            worker.join();
    }
};

Promoter &promoter() {
    static Promoter p;
    return p;
}

int run_promotion(EmuEnvState &emuenv, const char *guest_path, int sync) {
    Promoter &p = promoter();
    if (!guest_path)
        return static_cast<int>(promote::ERROR_INVALID_PACKAGE);
    const fs::path folder = expand_path(emuenv.io, guest_path, emuenv.vita_fs_path);
    const fs::path vita_fs_path = emuenv.vita_fs_path;
    const fs::path cache_path = emuenv.cache_path;
    const int sys_lang = emuenv.cfg.sys_lang;

    std::unique_lock<std::mutex> lock(p.mutex);
    if (p.state.load() != 0)
        return static_cast<int>(promote::ERROR_BUSY);
    if (p.worker.joinable())
        p.worker.join();
    p.state = 1;
    p.result = 0;
    LOG_INFO("Promoter: promoting {} ({})", guest_path, sync ? "sync" : "async");
    const auto work = [&p, folder, vita_fs_path, cache_path, sys_lang] {
        try { // a full or removed storage is an answer for the caller, not the end of the process
            p.result = static_cast<int>(promote::promote_folder(vita_fs_path, cache_path, sys_lang, folder).error);
        } catch (const std::exception &error) {
            LOG_ERROR("Promoter: {} not installed: {}", folder, error.what());
            p.result = static_cast<int>(promote::ERROR_IO);
        }
        p.state = 0;
    };
    if (sync) {
        lock.unlock();
        work();
        return p.result.load();
    }
    p.worker = std::thread(work);
    return 0;
}

} // namespace

EXPORT(int, scePromoterUtilityCheckExist) {
    return UNIMPLEMENTED();
}

EXPORT(int, scePromoterUtilityDeletePkg) {
    return UNIMPLEMENTED();
}

EXPORT(int, scePromoterUtilityExit) {
    Promoter &p = promoter();
    std::thread worker;
    {
        const std::lock_guard<std::mutex> lock(p.mutex);
        p.inited = false;
        worker = std::move(p.worker);
    }
    // a running promotion finishes (the installed title must not be left half moved)
    if (worker.joinable())
        worker.join();
    return 0;
}

EXPORT(int, scePromoterUtilityGetResult, int *res) {
    if (!res)
        return RET_ERROR(promote::ERROR_INVALID_PACKAGE);
    *res = promoter().result.load();
    return 0;
}

EXPORT(int, scePromoterUtilityGetSize) {
    return UNIMPLEMENTED();
}

EXPORT(int, scePromoterUtilityGetState, int *state) {
    if (!state)
        return RET_ERROR(promote::ERROR_INVALID_PACKAGE);
    *state = promoter().state.load();
    return 0;
}

EXPORT(int, scePromoterUtilityInit) {
    Promoter &p = promoter();
    const std::lock_guard<std::mutex> lock(p.mutex);
    p.inited = true;
    return 0;
}

EXPORT(int, scePromoterUtilityPromoteImport) {
    return UNIMPLEMENTED();
}

EXPORT(int, scePromoterUtilityPromotePkg, const char *path, int sync) {
    // the license of NoNpDrm content travels in the folder (sce_sys/package/work.bin) either way
    const int res = run_promotion(emuenv, path, sync);
    return res < 0 ? RET_ERROR(static_cast<uint32_t>(res)) : res;
}

EXPORT(int, scePromoterUtilityPromotePkgWithRif, const char *path, int sync) {
    const int res = run_promotion(emuenv, path, sync);
    return res < 0 ? RET_ERROR(static_cast<uint32_t>(res)) : res;
}

EXPORT(int, scePromoterUtilityRemoveSavedata) {
    return UNIMPLEMENTED();
}

EXPORT(int, scePromoterUtilityUpdateLiveArea) {
    return UNIMPLEMENTED();
}

EXPORT(int, scePromoterUtilityUpdateUpgradableStatus) {
    return UNIMPLEMENTED();
}
