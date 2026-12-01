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

// EmuCoreV adapter layer: the guest's network and package transfers meet the Android side here.
//  - Emulator.nativeSetHostNetwork pushes the host's default network (SceNetCtl/SceNet/SceHttp online state);
//  - SceHttp hands large file bodies to the system DownloadManager through the Emulator activity
//    (guestDownloadOpen / guestDownloadQuery / guestDownloadConsumed);
//  - the package promoter reports installs (guestInstallState) so the app's UIs show and register them;
//  - the shell's background downloader (SceDownload) queues packages with the host downloader, which
//    installs them when they complete (guestBackgroundDownload).
// The activity methods are called from guest threads; SDL attaches them to the VM.

#include <http/client.h>
#include <util/android_jni.h>
#include <modules/background_download.h>
#include <net/host_network.h>
#include <packages/promote.h>
#include <util/log.h>

#include <SDL3/SDL_system.h>
#include <jni.h>

#include <mutex>
#include <optional>
#include <string>
#include <utility>

namespace {

std::mutex g_mutex;
jobject g_activity = nullptr; // global ref to the Emulator activity that registered the bridge

std::string to_string(JNIEnv *env, jstring value) {
    if (!value)
        return {};
    const char *chars = env->GetStringUTFChars(value, nullptr);
    std::string result = chars ? chars : "";
    env->ReleaseStringUTFChars(value, chars);
    return result;
}

// Runs `fn(env, activity, method)` for an activity method; false when the activity/method is missing or threw.
template <typename Fn>
bool with_activity_method(const char *name, const char *signature, Fn &&fn) {
    auto *env = static_cast<JNIEnv *>(ecv::android_jni::env());
    if (!env)
        return false;
    jobject activity = nullptr;
    {
        const std::lock_guard<std::mutex> lock(g_mutex);
        if (g_activity)
            activity = env->NewLocalRef(g_activity);
    }
    if (!activity)
        return false;
    bool ok = false;
    if (jclass clazz = env->GetObjectClass(activity)) {
        if (jmethodID method = env->GetMethodID(clazz, name, signature)) {
            fn(env, activity, method);
            ok = !env->ExceptionCheck();
        }
        env->DeleteLocalRef(clazz);
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        ok = false;
    }
    env->DeleteLocalRef(activity);
    return ok;
}

std::optional<std::pair<int64_t, std::string>> download_open(const ecv::http::DownloadRequest &request) {
    std::string answer;
    const bool called = with_activity_method("guestDownloadOpen", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;J)Ljava/lang/String;",
        [&](JNIEnv *env, jobject activity, jmethodID method) {
            jstring url = env->NewStringUTF(request.url.c_str());
            jstring headers = env->NewStringUTF(request.headers.c_str());
            jstring title = env->NewStringUTF(request.title.c_str());
            jstring title_id = env->NewStringUTF(request.title_id.c_str());
            jstring content_id = env->NewStringUTF(request.content_id.c_str());
            auto result = static_cast<jstring>(env->CallObjectMethod(activity, method, url, headers, title, title_id, content_id, static_cast<jlong>(request.total)));
            if (!env->ExceptionCheck() && result) {
                answer = to_string(env, result);
                env->DeleteLocalRef(result);
            }
            env->DeleteLocalRef(url);
            env->DeleteLocalRef(headers);
            env->DeleteLocalRef(title);
            env->DeleteLocalRef(title_id);
            env->DeleteLocalRef(content_id);
        });
    const size_t bar = answer.find('|');
    if (!called || bar == std::string::npos || bar == 0 || bar + 1 >= answer.size())
        return std::nullopt;
    try {
        return std::make_pair(static_cast<int64_t>(std::stoll(answer.substr(0, bar))), answer.substr(bar + 1));
    } catch (...) {
        return std::nullopt;
    }
}

ecv::http::DownloadStatus download_query(int64_t id) {
    ecv::http::DownloadStatus status;
    status.status = ecv::http::DL_FAILED;
    status.reason = 0;
    with_activity_method("guestDownloadQuery", "(J)[J", [&](JNIEnv *env, jobject activity, jmethodID method) {
        auto values = static_cast<jlongArray>(env->CallObjectMethod(activity, method, static_cast<jlong>(id)));
        if (env->ExceptionCheck() || !values)
            return;
        if (env->GetArrayLength(values) >= 4) {
            jlong v[4]{};
            env->GetLongArrayRegion(values, 0, 4, v);
            status.status = static_cast<int>(v[0]);
            status.bytes = v[1] > 0 ? static_cast<uint64_t>(v[1]) : 0;
            status.total = v[2];
            status.reason = v[3];
        }
        env->DeleteLocalRef(values);
    });
    return status;
}

void download_consumed(int64_t id) {
    with_activity_method("guestDownloadConsumed", "(J)V", [&](JNIEnv *env, jobject activity, jmethodID method) {
        env->CallVoidMethod(activity, method, static_cast<jlong>(id));
    });
}

void install_event(const promote::Event &event) {
    with_activity_method("guestInstallState", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;II)V", [&](JNIEnv *env, jobject activity, jmethodID method) {
        jstring title_id = env->NewStringUTF(event.title_id.c_str());
        jstring content_id = env->NewStringUTF(event.content_id.c_str());
        jstring title = env->NewStringUTF(event.title.c_str());
        env->CallVoidMethod(activity, method, title_id, content_id, title, static_cast<jint>(event.type), static_cast<jint>(event.percent));
        env->DeleteLocalRef(title_id);
        env->DeleteLocalRef(content_id);
        env->DeleteLocalRef(title);
    });
}

bool background_download(const bgdl::Task &task) {
    bool accepted = false;
    with_activity_method("guestBackgroundDownload", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;IILjava/lang/String;Z)Z",
        [&](JNIEnv *env, jobject activity, jmethodID method) {
            jstring url = env->NewStringUTF(task.url.c_str());
            jstring title = env->NewStringUTF(task.title.c_str());
            jstring license = env->NewStringUTF(task.license_path.c_str());
            jstring directory = env->NewStringUTF(task.directory.c_str());
            accepted = env->CallBooleanMethod(activity, method, url, title, license, static_cast<jint>(task.type), static_cast<jint>(task.id), directory,
                                      task.unsupported ? JNI_TRUE : JNI_FALSE) == JNI_TRUE;
            env->DeleteLocalRef(url);
            env->DeleteLocalRef(title);
            env->DeleteLocalRef(license);
            env->DeleteLocalRef(directory);
        });
    return accepted;
}

void attach_activity(JNIEnv *env, jobject activity) {
    {
        const std::lock_guard<std::mutex> lock(g_mutex);
        if (g_activity && env->IsSameObject(g_activity, activity))
            return;
        if (g_activity)
            env->DeleteGlobalRef(g_activity);
        g_activity = env->NewGlobalRef(activity);
    }
    auto host = std::make_shared<ecv::http::DownloadHost>();
    host->open = download_open;
    host->query = download_query;
    host->consumed = download_consumed;
    ecv::http::set_download_host(host);
    promote::set_observer(install_event);
    bgdl::set_queue(background_download);
}

} // namespace

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_core_vita_Emulator_nativeSetHostNetwork(
    JNIEnv *env,
    jobject thiz,
    jboolean connected,
    jstring ipv4,
    jstring netmask,
    jstring gateway,
    jstring dns1,
    jstring dns2,
    jboolean wifi,
    jstring ssid) {
    attach_activity(env, thiz);
    host_network::set(connected == JNI_TRUE, wifi == JNI_TRUE, to_string(env, ipv4), to_string(env, netmask), to_string(env, gateway),
        to_string(env, dns1), to_string(env, dns2), to_string(env, ssid));
    LOG_INFO("Host network: {} ({})", connected == JNI_TRUE ? "online" : "offline", to_string(env, ipv4));
}
