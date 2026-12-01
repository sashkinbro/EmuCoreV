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

#include "jni_util.h"

std::string jstring_to_string(JNIEnv *env, jstring str) {
    const char *utf = env->GetStringUTFChars(str, nullptr);
    std::string result(utf);
    env->ReleaseStringUTFChars(str, utf);
    return result;
}

ScopedJniCallback::ScopedJniCallback(JNIEnv *env, jobject callback_obj, const char *method_name, const char *method_sig)
    : env_(env) {
    env->GetJavaVM(&java_vm_);
    callback_ = env->NewGlobalRef(callback_obj);
    jclass callback_class = env->GetObjectClass(callback_obj);
    method_ = env->GetMethodID(callback_class, method_name, method_sig);
    env->DeleteLocalRef(callback_class);
}

ScopedJniCallback::~ScopedJniCallback() {
    if (!callback_ || !java_vm_)
        return;

    JNIEnv *env = nullptr;
    bool attached = false;
    const jint result = java_vm_->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6);
    if (result == JNI_EDETACHED) {
        attached = java_vm_->AttachCurrentThread(&env, nullptr) == JNI_OK;
        if (!env)
            return;
    } else if (result != JNI_OK) {
        return;
    }

    env->DeleteGlobalRef(callback_);
    callback_ = nullptr;

    if (attached)
        java_vm_->DetachCurrentThread();
}

void ScopedJniCallback::call_progress(int percent, const char *status) const {
    if (!callback_ || !method_ || !env_)
        return;

    jstring jstatus = env_->NewStringUTF(status);
    env_->CallVoidMethod(callback_, method_, static_cast<jint>(percent), jstatus);
    env_->DeleteLocalRef(jstatus);

    if (env_->ExceptionCheck()) {
#ifndef NDEBUG
        env_->ExceptionDescribe();
#endif
        env_->ExceptionClear();
    }
}
