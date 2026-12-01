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
#ifdef __ANDROID__

#include <util/android_jni.h>

#include <pthread.h>

#include <mutex>

namespace ecv::android_jni {

namespace {

std::mutex mutex;
JavaVM *vm = nullptr;
jobject context_ref = nullptr;
pthread_key_t detach_key;
pthread_once_t detach_key_once = PTHREAD_ONCE_INIT;

void detach_thread(void *) {
    if (vm)
        vm->DetachCurrentThread();
}

void make_detach_key() {
    pthread_key_create(&detach_key, detach_thread);
}

} // namespace

void set_context(JNIEnv *env, jobject context) {
    const std::lock_guard lock(mutex);
    if (!vm)
        env->GetJavaVM(&vm);
    if (context_ref)
        env->DeleteGlobalRef(context_ref);
    context_ref = context ? env->NewGlobalRef(context) : nullptr;
}

JNIEnv *env() {
    JavaVM *machine;
    {
        const std::lock_guard lock(mutex);
        machine = vm;
    }
    if (!machine)
        return nullptr;

    JNIEnv *result = nullptr;
    if (machine->GetEnv(reinterpret_cast<void **>(&result), JNI_VERSION_1_6) == JNI_OK)
        return result;
    if (machine->AttachCurrentThread(&result, nullptr) != JNI_OK)
        return nullptr;
    // A thread attached here is detached by its destructor; a thread attached by the VM owner is never touched.
    pthread_once(&detach_key_once, make_detach_key);
    pthread_setspecific(detach_key, result);
    return result;
}

jobject context() {
    JNIEnv *current = env();
    if (!current)
        return nullptr;
    const std::lock_guard lock(mutex);
    return context_ref ? current->NewLocalRef(context_ref) : nullptr;
}

} // namespace ecv::android_jni

#endif
