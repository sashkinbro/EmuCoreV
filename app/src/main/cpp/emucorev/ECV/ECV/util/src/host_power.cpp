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
#include <util/host_power.h>

#ifdef __ANDROID__
#include <util/android_jni.h>
#endif

namespace host_power {

#ifdef __ANDROID__

namespace {

// Reads the sticky ACTION_BATTERY_CHANGED broadcast; every JNI failure leaves the Info unknown.
Info query_android(JNIEnv *env) {
    Info info;
    jobject context = ecv::android_jni::context();
    if (!context)
        return info;

    auto clear = [env]() {
        if (env->ExceptionCheck())
            env->ExceptionClear();
    };

    jclass filter_class = env->FindClass("android/content/IntentFilter");
    jclass context_class = env->GetObjectClass(context);
    jclass intent_class = env->FindClass("android/content/Intent");
    clear();
    if (filter_class && context_class && intent_class) {
        jmethodID filter_init = env->GetMethodID(filter_class, "<init>", "(Ljava/lang/String;)V");
        jmethodID register_receiver = env->GetMethodID(context_class, "registerReceiver",
            "(Landroid/content/BroadcastReceiver;Landroid/content/IntentFilter;)Landroid/content/Intent;");
        jmethodID get_int = env->GetMethodID(intent_class, "getIntExtra", "(Ljava/lang/String;I)I");
        jmethodID get_bool = env->GetMethodID(intent_class, "getBooleanExtra", "(Ljava/lang/String;Z)Z");
        clear();
        if (filter_init && register_receiver && get_int && get_bool) {
            jstring action = env->NewStringUTF("android.intent.action.BATTERY_CHANGED");
            jobject filter = env->NewObject(filter_class, filter_init, action);
            jobject intent = filter ? env->CallObjectMethod(context, register_receiver, nullptr, filter) : nullptr;
            clear();
            if (intent) {
                auto int_extra = [&](const char *name) {
                    jstring key = env->NewStringUTF(name);
                    const jint value = env->CallIntMethod(intent, get_int, key, static_cast<jint>(-1));
                    env->DeleteLocalRef(key);
                    return static_cast<int>(value);
                };
                jstring present_key = env->NewStringUTF("present");
                const bool present = env->CallBooleanMethod(intent, get_bool, present_key, JNI_FALSE) == JNI_TRUE;
                env->DeleteLocalRef(present_key);
                const int plugged = int_extra("plugged");
                const int status = int_extra("status");
                const int level = int_extra("level");
                const int scale = int_extra("scale");
                clear();

                constexpr int battery_status_full = 5;
                if (!present)
                    info.state = State::NoBattery;
                else if (plugged > 0)
                    info.state = status == battery_status_full ? State::Charged : State::Charging;
                else if (plugged == 0)
                    info.state = State::OnBattery;
                if (present && level >= 0 && scale > 0)
                    info.percent = level * 100 / scale;
                env->DeleteLocalRef(intent);
            }
            if (filter)
                env->DeleteLocalRef(filter);
            env->DeleteLocalRef(action);
        }
    }
    if (filter_class)
        env->DeleteLocalRef(filter_class);
    if (context_class)
        env->DeleteLocalRef(context_class);
    if (intent_class)
        env->DeleteLocalRef(intent_class);
    env->DeleteLocalRef(context);
    return info;
}

} // namespace

#endif

Info query() {
#ifdef __ANDROID__
    if (JNIEnv *env = ecv::android_jni::env())
        return query_android(env);
#endif
    return {};
}

} // namespace host_power
