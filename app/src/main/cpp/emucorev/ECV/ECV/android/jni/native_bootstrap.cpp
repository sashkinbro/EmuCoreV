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

#include <session/session.h>
#include "jni_util.h"
#include "archive.h"

#include <app/functions.h>
#include <compat/functions.h>
#include <compat/state.h>
#include <config/functions.h>
#include <config/settings.h>
#include <config/version.h>
#include <modules/module_parent.h>
#include <renderer/functions.h>
#include <util/log.h>
#include <util/mem_snapshot.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cstdlib>
#include <filesystem>
#include <span>
#include <vector>

namespace {

constexpr jint k_preinstalled_firmware_bit = 1 << 0;
constexpr jint k_main_firmware_bit = 1 << 1;
constexpr jint k_font_firmware_bit = 1 << 2;

std::string format_app_version() {
    std::string version = core_version;
    version += "-";
    version += std::to_string(app_number);
    version += "-";
    version += app_hash;
    return version;
}

bool prepare_frontend_runtime() {
    SDL_SetMainReady();

    if (SDL_WasInit(SDL_INIT_CAMERA) & SDL_INIT_CAMERA)
        return true;

    if (!SDL_InitSubSystem(SDL_INIT_CAMERA)) {
        LOG_WARN("SDL camera initialisation failed, continuing without it: {}", SDL_GetError());
    }

    return true;
}

jint to_firmware_state_mask(const app::FirmwareState &state) {
    jint mask = 0;
    if (state.preinstalled_package)
        mask |= k_preinstalled_firmware_bit;
    if (state.main_firmware)
        mask |= k_main_firmware_bit;
    if (state.font_package)
        mask |= k_font_firmware_bit;
    return mask;
}

} // namespace

extern "C" {

JNIEXPORT jboolean JNICALL
ECV_initWithPaths(JNIEnv *env, jstring storage_path_str, jstring vita_path_str) {
    const fs::path storage_path = fs::path(jstring_to_string(env, storage_path_str)) / "";
    const fs::path vita_path = fs::path(jstring_to_string(env, vita_path_str)) / "";
    return ecv::session().init(storage_path, vita_path) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
ECV_NativeBridge_NativeLib_prepareFrontend(JNIEnv *, jclass) {
    return prepare_frontend_runtime() ? JNI_TRUE : JNI_FALSE;
}
JNIEXPORT void JNICALL
ECV_NativeBridge_NativeLib_onTrimMemory(JNIEnv *, jclass, jint level) {
    // Android is warning it may reclaim memory and/or kill us
    LOG_WARN("[ANDROID MEMORY] onTrimMemory level={} - OS under memory pressure, an OOM kill may follow", static_cast<int>(level));
    logging::flush();

    constexpr int trim_running_low = 10;
    if (static_cast<int>(level) < trim_running_low)
        return;

    // Hand the request to the render thread - it owns every GPU object involved. Keep the highest
    // level seen until it is serviced.
    std::atomic<int> &pending = mem_diag::pending_trim_level;
    int seen = pending.load(std::memory_order_relaxed);
    while (static_cast<int>(level) > seen
        && !pending.compare_exchange_weak(seen, static_cast<int>(level), std::memory_order_relaxed))
        ;
}

JNIEXPORT jboolean JNICALL
ECV_NativeBridge_NativeLib_init(JNIEnv *env, jclass, jstring storage_path_str) {
    const std::string storage = jstring_to_string(env, storage_path_str);
    const fs::path storage_path = fs::path(storage) / "";
    const std::string vita = (storage_path / "vita" / "").string();
    jstring vita_path_str = env->NewStringUTF(vita.c_str());
    if (!vita_path_str)
        return JNI_FALSE;
    const jboolean result = ECV_initWithPaths(env, storage_path_str, vita_path_str);
    env->DeleteLocalRef(vita_path_str);
    return result;
}

JNIEXPORT jboolean JNICALL
ECV_NativeBridge_NativeLib_isInitialized(JNIEnv *, jclass) {
    return ecv::session().emuenv() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
ECV_NativeBridge_NativeLib_isOfficialBuild(JNIEnv *, jclass) {
    return is_official_build ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
ECV_NativeBridge_NativeLib_refreshAppsList(JNIEnv *, jclass) {
    auto *emuenv = ecv::session().emuenv();
    if (!emuenv)
        return;

    app::scan_apps(*emuenv);
}

JNIEXPORT jint JNICALL
ECV_NativeBridge_NativeLib_getFirmwareInstallStateMask(JNIEnv *, jclass) {
    auto *emuenv = ecv::session().emuenv();
    if (!emuenv)
        return 0;

    return to_firmware_state_mask(app::get_firmware_state(*emuenv));
}

JNIEXPORT jstring JNICALL
ECV_NativeBridge_NativeLib_getAppVersion(JNIEnv *env, jclass) {
    const std::string version = format_app_version();
    return env->NewStringUTF(version.c_str());
}

JNIEXPORT jstring JNICALL
ECV_NativeBridge_NativeLib_getCompatibilityDatabaseVersion(JNIEnv *env, jclass) {
    auto *emuenv = ecv::session().emuenv();
    if (!emuenv)
        return env->NewStringUTF("");

    return env->NewStringUTF(emuenv->compat.db_updated_at.c_str());
}

JNIEXPORT jboolean JNICALL
ECV_NativeBridge_NativeLib_installCompatibilityDatabase(JNIEnv *env, jclass, jbyteArray zip_bytes, jstring version_str) {
    auto *emuenv = ecv::session().emuenv();
    if (!emuenv || !zip_bytes || !version_str)
        return JNI_FALSE;

    const jsize zip_size = env->GetArrayLength(zip_bytes);
    if (zip_size <= 0)
        return JNI_FALSE;

    std::vector<uint8_t> zip_data(static_cast<size_t>(zip_size));
    env->GetByteArrayRegion(zip_bytes, 0, zip_size, reinterpret_cast<jbyte *>(zip_data.data()));

    const std::string version = jstring_to_string(env, version_str);
    const bool ok = compat::install_db(
        emuenv->compat,
        std::filesystem::path(emuenv->cache_path.string()),
        std::span<const uint8_t>(zip_data.data(), zip_data.size()),
        version);

    return ok ? JNI_TRUE : JNI_FALSE;
}

} // extern "C"
