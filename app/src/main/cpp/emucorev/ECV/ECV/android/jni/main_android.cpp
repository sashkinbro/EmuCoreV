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

#include "jni_util.h"
#include <util/android_jni.h>

#include <session/session.h>
#include <util/log.h>

#include <hostio/hostio.h>

#include <atomic>
#include <string>
#include <vector>

// The debug front camera probe (camera module); absent when it is not built.
extern "C" __attribute__((weak)) int ECV_FrontCameraProbe(int, char **);

namespace {

jmethodID get_optional_activity_method(JNIEnv *env, jclass clazz, const char *name, const char *signature) {
    const jmethodID method_id = env->GetMethodID(clazz, name, signature);
    if (!method_id && env->ExceptionCheck())
        env->ExceptionClear();
    return method_id;
}

void clear_activity_callback_exception(JNIEnv *env) {
    if (env->ExceptionCheck()) {
#ifndef NDEBUG
        env->ExceptionDescribe();
#endif
        env->ExceptionClear();
    }
}

// Calls an optional method of the running Emulator activity. A Java/native version mismatch must not leave a
// NoSuchMethodError pending on this thread. Returns false when the activity or the method is unreachable.
template <typename Call>
bool call_activity(const char *name, const char *signature, Call &&call) {
    auto *env = static_cast<JNIEnv *>(ecv::android_jni::env());
    auto activity = static_cast<jobject>(ecv::android_jni::context());
    if (!env || !activity)
        return false;
    const auto clazz = env->GetObjectClass(activity);
    const auto method = clazz ? get_optional_activity_method(env, clazz, name, signature) : nullptr;
    if (method)
        call(env, activity, method);
    clear_activity_callback_exception(env);
    if (clazz)
        env->DeleteLocalRef(clazz);
    env->DeleteLocalRef(activity);
    return method != nullptr;
}

// The Emulator activity as the shell of the core session.
class AndroidSessionHost final : public ecv::SessionHost {
public:
    void on_launch_state_progress(float progress, bool active) override {
        call_activity("onLaunchStateProgress", "(FZ)V", [&](JNIEnv *env, jobject activity, jmethodID method) {
            env->CallVoidMethod(activity, method, progress, static_cast<jboolean>(active));
        });
    }

    void on_save_state_load_error(const std::string &reason) override {
        call_activity("showSaveStateLoadError", "(Ljava/lang/String;)V", [&](JNIEnv *env, jobject activity, jmethodID method) {
            const auto message = env->NewStringUTF(reason.c_str());
            if (message) {
                env->CallVoidMethod(activity, method, message);
                env->DeleteLocalRef(message);
            }
        });
    }

    bool on_state_frame(uint64_t generation, bool ready) override {
        return call_activity(ready ? "onStateFrameReady" : "onStateFramePending", "(J)V",
            [&](JNIEnv *env, jobject activity, jmethodID method) {
                env->CallVoidMethod(activity, method, static_cast<jlong>(generation));
            });
    }

    void on_open_pause_menu() override {
        call_activity("openPauseMenuFromController", "()V", [&](JNIEnv *env, jobject activity, jmethodID method) {
            env->CallVoidMethod(activity, method);
        });
    }

    void on_game_started(const std::string &title_id) override {
        call_activity("setCurrentGameId", "(Ljava/lang/String;)V", [&](JNIEnv *env, jobject activity, jmethodID method) {
            jstring jgame_id = env->NewStringUTF(title_id.c_str());
            env->CallVoidMethod(activity, method, jgame_id);
            env->DeleteLocalRef(jgame_id);
        });
    }

    int display_rotation() override {
        jint rotation = -1;
        call_activity("getNativeDisplayRotation", "()I", [&](JNIEnv *env, jobject activity, jmethodID method) {
            rotation = env->CallIntMethod(activity, method);
        });
        return rotation;
    }
};

std::atomic<int> run_count{ 0 };

} // namespace

extern "C" {

// Runs one session on the calling thread (the shell's emulation thread). args are the launch arguments of the shell,
// e.g. {"-r", "PCSE00000"}; returns when the session ended.
JNIEXPORT jint JNICALL
Java_com_sbro_emucorev_core_vita_HostBridge_runMain(JNIEnv *env, jclass, jobjectArray args) {
    ecv::LaunchArgs launch;
    const jsize count = args ? env->GetArrayLength(args) : 0;
    std::vector<std::string> argv;
    for (jsize i = 0; i < count; ++i) {
        auto *value = static_cast<jstring>(env->GetObjectArrayElement(args, i));
        argv.push_back(value ? jstring_to_string(env, value) : std::string());
        if (value)
            env->DeleteLocalRef(value);
    }
    for (size_t i = 0; i < argv.size(); i++) {
        if (argv[i] == "-r" && i + 1 < argv.size()) {
            launch.title_id = argv[i + 1];
            i++;
        } else if (argv[i] == "-loadstate" && i + 1 < argv.size()) {
            launch.load_state_path = argv[i + 1];
            i++;
        }
    }

    ++run_count;
    install_host_outputs();
    AndroidSessionHost host;
    return ecv::session().run(launch, host);
}

JNIEXPORT jint JNICALL
Java_com_sbro_emucorev_core_vita_HostBridge_runFrontCameraProbe(JNIEnv *, jclass) {
    return ECV_FrontCameraProbe ? ECV_FrontCameraProbe(0, nullptr) : -1;
}

// How many sessions this process started: the shell lets one process host a single session.
JNIEXPORT jint JNICALL
Java_com_sbro_emucorev_core_vita_HostBridge_sessionRunCount(JNIEnv *, jclass) {
    return run_count.load();
}

JNIEXPORT jboolean JNICALL
Java_com_sbro_emucorev_core_vita_HostBridge_requestQuit(JNIEnv *, jclass) {
    ecv::session().request_stop();
    // A quit request also reaches a launch loop that has not started yet.
    hostio::Event quit;
    quit.type = hostio::EventType::Quit;
    hostio::post(std::move(quit));
    return JNI_TRUE;
}

} // extern "C"
