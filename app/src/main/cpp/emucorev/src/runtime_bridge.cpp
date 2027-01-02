// EmuCoreV adapter layer (Layer 2).
//
// Runtime JNI bridge that pushes UI-driven toggles into the active vanilla
// Vita3K emulation state. Reaches the core through ecv::session(); vita3k
// itself remains untouched.

#include "interface.h"

#include <app/functions.h>
#include <audio/state.h>
#include <camera/capture.h>
#include <app/session_controller.h>
#include <session/session.h>
#include <session/ime_control.h>
#include <config/state.h>
#include <emuenv/state.h>
#include <io/state.h>
#include <renderer/frame_gen_model.h>
#include <renderer/state.h>
#include <ime/keyboard.h>
#include <ime/functions.h>
#include <dialog/state.h>
#include <emucorev/live_resolution.h>
#include <emucorev/savestate/operation_mutex.h>

#include <android/log.h>
#include <jni.h>
#include <hostio/hostio.h>

#include <algorithm>
#include <string>

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_setAudioVolume(
    JNIEnv * /*env*/,
    jobject /*thiz*/,
    jint volume) {
    if (auto *emuenv = ecv::session().emuenv()) {
        emuenv->cfg.audio_volume = volume;
        emuenv->cfg.current_config.audio_volume = volume;
        app::apply_runtime_settings(*emuenv);
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_notifyRecordAudioGranted(
    JNIEnv * /*env*/,
    jobject /*thiz*/) {
    if (auto *emuenv = ecv::session().emuenv())
        emuenv->audio.in_port.reopen_requested.store(true);
}

// The system answer to the CAMERA permission prompt the core raised through requestCameraPermission().
extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_notifyCameraPermissionResult(
    JNIEnv * /*env*/,
    jobject /*thiz*/,
    jboolean granted) {
    ecv_camera::camera_permission_result(granted == JNI_TRUE);
}

/**
 * Microphone (sceAudioIn) user settings for the running or next session: enabled flag, host gain in
 * percent and the Android input device id (0 = system default). The values live in process-wide
 * settings so a call made before the emulator environment exists is not lost.
 */
extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_setMicrophoneSettings(
    JNIEnv * /*env*/,
    jobject /*thiz*/,
    jboolean enabled,
    jint gainPercent,
    jint deviceId) {
    auto &settings = ecv_audio_in::settings();
    const bool was_enabled = settings.enabled.exchange(enabled == JNI_TRUE);
    const int previous_device = settings.device_id.exchange(deviceId > 0 ? deviceId : 0);
    settings.gain_percent = ecv_audio_in::clamp_gain(gainPercent);
    if (auto *emuenv = ecv::session().emuenv()) {
        if (was_enabled != (enabled == JNI_TRUE) || previous_device != settings.device_id.load())
            audio_in_settings_changed(emuenv->audio.in_port);
    }
}

/** Menu pause / background: releases the capture stream (OS mic indicator off), re-opened on resume. */
extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_setMicrophoneSuspended(
    JNIEnv * /*env*/,
    jobject /*thiz*/,
    jboolean suspended) {
    if (auto *emuenv = ecv::session().emuenv()) {
        audio_in_set_suspended(emuenv->audio.in_port, suspended == JNI_TRUE);
    } else {
        ecv_audio_in::settings().suspended = suspended == JNI_TRUE;
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_applyRuntimeCoreSettings(
    JNIEnv *env,
    jobject /*thiz*/,
    jboolean vSync,
    jstring aspectRatio,
    jint frameLimit,
    jboolean showCompileShaders) {
    const char *ratio_name = aspectRatio ? env->GetStringUTFChars(aspectRatio, nullptr) : nullptr;
    const std::string aspect_ratio = ratio_name ? ratio_name : "auto";
    if (ratio_name)
        env->ReleaseStringUTFChars(aspectRatio, ratio_name);
    std::lock_guard lock(emucorev::savestate::save_state_operation_mutex()); // the session can be started, loaded into or ended meanwhile
    if (auto *emuenv = ecv::session().emuenv()) {
        auto &cfg = emuenv->cfg;
        auto &current = cfg.current_config;

        current.v_sync = vSync == JNI_TRUE;
        current.aspect_ratio = aspect_ratio;
        // 0 = Auto (no limit of ours); any other value is clamped to 10..60 FPS (matches FrameLimit.kt).
        // Only presentation is limited; the guest keeps its own pacing.
        const int normalized_frame_limit = frameLimit <= 0 ? 0 : std::clamp<int>(frameLimit, 10, 60);
        renderer::app_frame_limit().store(normalized_frame_limit, std::memory_order_relaxed);
        if (emuenv->renderer)
            emuenv->renderer->frame_limit.store(renderer::combined_frame_limit(), std::memory_order_relaxed);
        current.show_compile_shaders = showCompileShaders == JNI_TRUE;

        app::apply_runtime_settings(*emuenv);
    }
}

/**
 * Switch the running game's frame-rate mode (0 = its own rate, 30 or 60) without a restart. Returns what the core
 * used: 0 own rate, 1 VitaGrafix patch, 2 vblank hack, 3 presentation cap, -1 no game running.
 */
extern "C" JNIEXPORT jint JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_setFrameRateMode(JNIEnv * /*env*/, jobject /*thiz*/, jint fps) {
    // Same boundary as Save/Load: never patch guest memory while a state is being written or read.
    std::lock_guard lock(emucorev::savestate::save_state_operation_mutex());
    auto *controller = ecv::session().controller();
    auto *emuenv = ecv::session().emuenv();
    if (!controller || !controller->is_running() || !emuenv)
        return -1;
    return set_frame_rate_mode(*emuenv, fps == 30 || fps == 60 ? fps : 0);
}

/** Largest internal resolution multiplier the running session can switch to live; 0 if none. */
extern "C" JNIEXPORT jfloat JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_getLiveResolutionLimit(
    JNIEnv * /*env*/,
    jobject /*thiz*/) {
    std::lock_guard lock(emucorev::savestate::save_state_operation_mutex());
    auto *emuenv = ecv::session().emuenv();
    auto *controller = ecv::session().controller();
    if (!emuenv || !controller || !controller->is_running())
        return 0.0f;
    return emucorev::live_resolution::max_supported_multiplier(*emuenv);
}

/** Internal resolution multiplier the running session renders at; 0 if no session is running. */
extern "C" JNIEXPORT jfloat JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_getLiveResolutionMultiplier(
    JNIEnv * /*env*/,
    jobject /*thiz*/) {
    std::lock_guard lock(emucorev::savestate::save_state_operation_mutex());
    auto *emuenv = ecv::session().emuenv();
    auto *controller = ecv::session().controller();
    if (!emuenv || !emuenv->renderer || !controller || !controller->is_running())
        return 0.0f;
    return emuenv->renderer->res_multiplier;
}

/** Switches the internal resolution of the running (menu-paused) session. True once it is in effect. */
extern "C" JNIEXPORT jboolean JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_setLiveResolutionMultiplier(
    JNIEnv * /*env*/,
    jobject /*thiz*/,
    jfloat multiplier) {
    std::lock_guard lock(emucorev::savestate::save_state_operation_mutex());
    auto *emuenv = ecv::session().emuenv();
    auto *controller = ecv::session().controller();
    if (!emuenv || !controller || !controller->is_running())
        return JNI_FALSE;
    std::string error;
    const auto result = emucorev::live_resolution::apply(*emuenv, multiplier, error);
    if (result == emucorev::live_resolution::Result::Applied
        || result == emucorev::live_resolution::Result::Unchanged)
        return JNI_TRUE;
    __android_log_print(ANDROID_LOG_WARN, "EmuCoreV", "live resolution change rejected: %s", error.c_str());
    return JNI_FALSE;
}

/**
 * Frame-boundary variant of setLiveResolutionMultiplier: 1 applied, 0 failed, 2 a scene is open (nothing changed;
 * the caller lets the guest finish the scene and retries). allowMidScene = true never returns 2.
 */
extern "C" JNIEXPORT jint JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_setLiveResolutionMultiplierAtBoundary(
    JNIEnv * /*env*/,
    jobject /*thiz*/,
    jfloat multiplier,
    jboolean allow_mid_scene) {
    std::lock_guard lock(emucorev::savestate::save_state_operation_mutex());
    auto *emuenv = ecv::session().emuenv();
    auto *controller = ecv::session().controller();
    if (!emuenv || !controller || !controller->is_running())
        return 0;
    std::string error;
    const auto result = emucorev::live_resolution::apply(*emuenv, multiplier, error, allow_mid_scene == JNI_TRUE);
    if (result == emucorev::live_resolution::Result::Applied
        || result == emucorev::live_resolution::Result::Unchanged)
        return 1;
    if (result == emucorev::live_resolution::Result::SceneOpen)
        return 2;
    __android_log_print(ANDROID_LOG_WARN, "EmuCoreV", "live resolution change rejected: %s", error.c_str());
    return 0;
}

extern "C" JNIEXPORT jint JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_getLiveScreenFilterMask(JNIEnv *, jobject) {
    std::lock_guard lock(emucorev::savestate::save_state_operation_mutex());
    auto *emuenv = ecv::session().emuenv();
    if (!emuenv || !emuenv->renderer)
        return 0;
    return emuenv->renderer->get_supported_filters();
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_setLiveScreenFilter(
    JNIEnv *env,
    jobject /*thiz*/,
    jstring filter) {
    std::lock_guard lock(emucorev::savestate::save_state_operation_mutex());
    auto *emuenv = ecv::session().emuenv();
    if (!emuenv || !filter)
        return;
    const char *chars = env->GetStringUTFChars(filter, nullptr);
    if (!chars)
        return;
    emuenv->cfg.current_config.screen_filter = chars;
    env->ReleaseStringUTFChars(filter, chars);
    if (emuenv->renderer)
        emuenv->renderer->set_screen_filter(emuenv->cfg.current_config.screen_filter);
}

// "off", "performance" or "quality"; the running game takes it at its next frame.
extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_setLiveFrameGeneration(
    JNIEnv *env,
    jobject /*thiz*/,
    jstring mode) {
    std::lock_guard lock(emucorev::savestate::save_state_operation_mutex());
    auto *emuenv = ecv::session().emuenv();
    if (!emuenv || !mode)
        return;
    const char *chars = env->GetStringUTFChars(mode, nullptr);
    if (!chars)
        return;
    emuenv->cfg.current_config.frame_generation = chars;
    env->ReleaseStringUTFChars(mode, chars);
    if (emuenv->renderer)
        emuenv->renderer->frame_generation = static_cast<int>(renderer::frame_gen::mode_from_name(emuenv->cfg.current_config.frame_generation));
}

// Blocking (frame readback + image encode): callers must run it off the UI thread.
// Returns the absolute path of the written image, or null when nothing was saved.
extern "C" JNIEXPORT jstring JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_requestScreenshot(
    JNIEnv *env,
    jobject /*thiz*/) {
    std::unique_lock lock(emucorev::savestate::save_state_operation_mutex());
    auto *emuenv = ecv::session().emuenv();
    auto *controller = ecv::session().controller();
    if (!emuenv || !controller || !controller->is_running())
        return nullptr;
    fs::path saved_file;
    // the input of the game waits for the same lock: it is not held while the file is written
    if (!take_screenshot(*emuenv, saved_file, [&] { lock.unlock(); }))
        return nullptr;
    const std::string path = fs_utils::path_to_utf8(saved_file);
    return env->NewStringUTF(path.c_str());
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_setAppSessionMenuPaused(
    JNIEnv * /*env*/,
    jobject /*thiz*/,
    jboolean paused) {
    auto *controller = ecv::session().controller();
    if (!controller || !controller->is_running()) {
        return JNI_FALSE;
    }

    auto *emuenv = ecv::session().emuenv();
    if (!emuenv || !emuenv->renderer)
        return JNI_FALSE;
    auto &menu_paused = emuenv->renderer->android_menu_paused;
    const bool previous = menu_paused.exchange(paused == JNI_TRUE, std::memory_order_relaxed);
    if (!controller->set_pause_reason(app::AppSessionPauseReason::Menu, paused == JNI_TRUE)) {
        menu_paused.store(previous, std::memory_order_relaxed);
        return JNI_FALSE;
    }
    if (emuenv->io.app_path == "__VITA_NATIVE_LIBRARY__") {
        hostio::Event wake;
        wake.type = hostio::EventType::Wake;
        hostio::post(std::move(wake));
    }
    return JNI_TRUE;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_isNativeImeActive(
    JNIEnv * /*env*/,
    jobject /*thiz*/) {
    auto *emuenv = ecv::session().emuenv();
    auto *controller = ecv::session().controller();
    return emuenv && controller && controller->is_running() && is_any_ime_active(*emuenv)
        ? JNI_TRUE
        : JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_dismissNativeIme(
    JNIEnv * /*env*/,
    jobject /*thiz*/) {
    auto *emuenv = ecv::session().emuenv();
    auto *controller = ecv::session().controller();
    if (!emuenv || !controller || !controller->is_running()) {
        return JNI_FALSE;
    }

    const bool dismissed = dismiss_current_ime(*emuenv);
    if (dismissed) {
        ime::notify_ime_state_changed();
    }
    return dismissed ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_submitNativeIme(JNIEnv *, jobject) {
    auto *emuenv = ecv::session().emuenv();
    auto *controller = ecv::session().controller();
    if (!emuenv || !controller || !controller->is_running() || !is_any_ime_active(*emuenv))
        return JNI_FALSE;
    // Queue completion behind the pending text events. Completing directly
    // on the UI thread can return the old string before the final character arrives.
    hostio::Event event;
    event.type = hostio::EventType::ImeCompletion;
    hostio::post(std::move(event));
    return JNI_TRUE;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_editNativeIme(JNIEnv *env, jobject, jstring text, jint action) {
    auto *emuenv = ecv::session().emuenv();
    auto *controller = ecv::session().controller();
    if (!emuenv || !controller || !controller->is_running() || !text || action < 0 || action > 3)
        return JNI_FALSE;
    const jchar *chars = env->GetStringChars(text, nullptr);
    if (!chars)
        return JNI_FALSE;
    std::u16string input(reinterpret_cast<const char16_t *>(chars), env->GetStringLength(text));
    env->ReleaseStringChars(text, chars);
    {
        // Same lock order as the native snapshot/finish paths. Never callback to
        // Java while holding these locks: updates are posted to the UI thread.
        std::lock_guard<std::recursive_mutex> dialog_lock(emuenv->common_dialog.mutex);
        std::lock_guard<std::mutex> ime_lock(emuenv->ime.mutex);
        if (!is_any_ime_active(*emuenv))
            return JNI_FALSE;
        const bool multiline = is_ime_dialog_active(*emuenv) ? emuenv->common_dialog.ime.multiline
            : (emuenv->ime.param.option & SCE_IME_OPTION_MULTILINE) != 0;
        std::erase_if(input, [multiline](char16_t ch) { return ch == 0 || ch == u'\r' || (!multiline && ch == u'\n'); });
        switch (action) {
        case 0: ime_commit_text(emuenv->ime, input); break;
        case 1: ime_backspace(emuenv->ime); break;
        case 2: ime_cursor_left(emuenv->ime); break;
        case 3: ime_cursor_right(emuenv->ime); break;
        }
    }
    ime::notify_ime_state_changed();
    return JNI_TRUE;
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_getRunningGameTitle(
    JNIEnv *env,
    jobject /*thiz*/) {
    auto *controller = ecv::session().controller();
    auto *emuenv = ecv::session().emuenv();
    if (!controller || !controller->is_running() || !emuenv) {
        return env->NewStringUTF("");
    }

    return env->NewStringUTF(emuenv->current_app_title.c_str());
}
