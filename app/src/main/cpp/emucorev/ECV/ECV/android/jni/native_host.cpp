// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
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

// The shell's input and surface callbacks (com.sbro.emucorev.core.vita.HostBridge): they only record what the
// Android UI saw in hostio; the launch loop and the guest modules read it from there.

#include "jni_util.h"

#include <config/standard_picture.h>
#include <ctrl/state.h>
#include <dialog/state.h>
#include <emuenv/state.h>
#include <hostio/hostio.h>
#include <renderer/state.h>
#include <session/session.h>
#include <util/android_jni.h>
#include <util/host_power.h>

#include <jni.h>

#include <mutex>
#include <string>

namespace {

constexpr const char *host_bridge_class = "com.sbro.emucorev.core.vita.HostBridge";

void clear_pending_exception(JNIEnv *env) {
    if (env->ExceptionCheck())
        env->ExceptionClear();
}

} // namespace

// The motors and the phone vibrator are driven by the shell's HostBridge.
void install_host_outputs() {
    static std::once_flag once;
    std::call_once(once, [] {
        hostio::Outputs outputs;
        outputs.rumble = [](hostio::PadId id, float low, float high, int length_ms) {
            JNIEnv *env = ecv::android_jni::env();
            jclass bridge = env ? ecv::android_jni::app_class(env, host_bridge_class) : nullptr;
            if (!bridge)
                return;
            jmethodID method = env->GetStaticMethodID(bridge, "rumble", "(IFFI)V");
            if (method)
                env->CallStaticVoidMethod(bridge, method, static_cast<jint>(id), low, high, static_cast<jint>(length_ms));
            clear_pending_exception(env);
        };
        outputs.phone_vibrate = [](float strength, int length_ms) {
            JNIEnv *env = ecv::android_jni::env();
            jclass bridge = env ? ecv::android_jni::app_class(env, host_bridge_class) : nullptr;
            if (!bridge)
                return;
            jmethodID method = env->GetStaticMethodID(bridge, "vibratePhone", "(FI)V");
            if (method)
                env->CallStaticVoidMethod(bridge, method, strength, static_cast<jint>(length_ms));
            clear_pending_exception(env);
        };
        hostio::set_outputs(std::move(outputs));
    });
}

extern "C" {

JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_HostBridge_updateBattery(JNIEnv *, jclass,
    jboolean present, jint plugged, jint status, jint level, jint scale) {
    host_power::set_android_battery(present == JNI_TRUE, plugged, status, level, scale);
}


JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_HostBridge_surfaceCreated(JNIEnv *env, jclass, jobject surface) {
    hostio::window_created(env, surface);
}

JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_HostBridge_surfaceChanged(JNIEnv *, jclass, jint width, jint height) {
    hostio::window_resized(width, height);
}

JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_HostBridge_surfaceDestroyed(JNIEnv *, jclass) {
    hostio::window_destroyed();
}

// Pictures the running game has handed over; -1 without a game or while a dialog of the system stands over it
JNIEXPORT jlong JNICALL
Java_com_sbro_emucorev_core_vita_HostBridge_gamePictures(JNIEnv *, jclass) {
    const auto *emuenv = ecv::session().emuenv();
    if (!emuenv || !emuenv->renderer || emuenv->common_dialog.status == SCE_COMMON_DIALOG_STATUS_RUNNING)
        return -1;
    return static_cast<jlong>(emuenv->renderer->restore_presentation.frames());
}

// The screen stays black although the game draws: the picture gets a new surface
JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_HostBridge_replaceSurface(JNIEnv *, jclass) {
    if (auto *emuenv = ecv::session().emuenv(); emuenv && emuenv->renderer)
        emuenv->renderer->new_surface_wanted.store(true, std::memory_order_relaxed);
}

// The next launch goes with the standard picture settings, or with those of the user
JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_HostBridge_standardPicture(JNIEnv *, jclass, jboolean wanted) {
    config::standard_picture_wanted.store(wanted == JNI_TRUE, std::memory_order_relaxed);
}

JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_HostBridge_setBackground(JNIEnv *, jclass, jboolean background) {
    ecv::session().set_background(background == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_HostBridge_padAdded(JNIEnv *env, jclass, jint id, jstring name, jboolean can_rumble, jboolean dualshock) {
    install_host_outputs();
    hostio::pad_added(id, name ? jstring_to_string(env, name) : std::string(), can_rumble == JNI_TRUE, dualshock == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_HostBridge_padRemoved(JNIEnv *, jclass, jint id) {
    hostio::pad_removed(id);
}

JNIEXPORT jint JNICALL
Java_com_sbro_emucorev_core_vita_HostBridge_padPort(JNIEnv *, jclass, jint id) {
    auto *emuenv = ecv::session().emuenv();
    if (!emuenv)
        return -1;
    const std::lock_guard lock(emuenv->ctrl.mutex);
    const auto it = emuenv->ctrl.controllers.find(id);
    return it == emuenv->ctrl.controllers.end() ? -1 : it->second.port;
}

JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_HostBridge_padButton(JNIEnv *, jclass, jint id, jint button, jboolean down) {
    hostio::pad_button(id, button, down == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_HostBridge_padAxis(JNIEnv *, jclass, jint id, jint axis, jint value) {
    hostio::pad_axis(id, axis, static_cast<int16_t>(value));
}

JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_HostBridge_finger(JNIEnv *, jclass, jint type, jlong touch_id, jlong finger_id, jfloat x, jfloat y, jfloat pressure) {
    hostio::Event event;
    event.type = hostio::EventType::Finger;
    event.finger.type = static_cast<uint32_t>(type);
    event.finger.touchID = touch_id;
    event.finger.fingerID = finger_id;
    event.finger.x = x;
    event.finger.y = y;
    event.finger.pressure = pressure;
    hostio::post(std::move(event));
}

JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_HostBridge_imeKey(JNIEnv *, jclass, jint key_code) {
    hostio::Event event;
    event.type = hostio::EventType::ImeKey;
    event.code = key_code;
    hostio::post(std::move(event));
}

JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_HostBridge_imeText(JNIEnv *env, jclass, jstring text) {
    if (!text)
        return;
    hostio::Event event;
    event.type = hostio::EventType::ImeText;
    event.text = jstring_to_string(env, text);
    hostio::post(std::move(event));
}

JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_HostBridge_imeEditing(JNIEnv *env, jclass, jstring text) {
    hostio::Event event;
    event.type = hostio::EventType::ImeEditing;
    event.text = text ? jstring_to_string(env, text) : std::string();
    hostio::post(std::move(event));
}

} // extern "C"
