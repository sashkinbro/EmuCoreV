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

#include <android/asset_manager_jni.h>
#include <pthread.h>

#include <map>
#include <mutex>
#include <string>

namespace ecv::android_jni {

namespace {

std::mutex mutex;
JavaVM *vm = nullptr;
jobject context_ref = nullptr;
jobject assets_ref = nullptr;
AAssetManager *assets = nullptr;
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

    // The asset manager belongs to the context; keep a reference so it stays valid for native readers.
    if (assets_ref) {
        env->DeleteGlobalRef(assets_ref);
        assets_ref = nullptr;
        assets = nullptr;
    }
    if (context) {
        jclass context_class = env->GetObjectClass(context);
        jmethodID get_assets = context_class ? env->GetMethodID(context_class, "getAssets", "()Landroid/content/res/AssetManager;") : nullptr;
        jobject manager = get_assets ? env->CallObjectMethod(context, get_assets) : nullptr;
        if (env->ExceptionCheck())
            env->ExceptionClear();
        if (manager) {
            assets_ref = env->NewGlobalRef(manager);
            assets = AAssetManager_fromJava(env, assets_ref);
            env->DeleteLocalRef(manager);
        }
        if (context_class)
            env->DeleteLocalRef(context_class);
    }
}

AAssetManager *asset_manager() {
    const std::lock_guard lock(mutex);
    return assets;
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

jclass app_class(JNIEnv *current, const char *dotted_name) {
    static std::map<std::string, jclass> classes;
    {
        const std::lock_guard lock(mutex);
        const auto found = classes.find(dotted_name);
        if (found != classes.end())
            return found->second;
    }
    jobject ctx = context();
    if (!ctx)
        return nullptr;
    jclass context_class = current->GetObjectClass(ctx);
    jmethodID get_loader = context_class ? current->GetMethodID(context_class, "getClassLoader", "()Ljava/lang/ClassLoader;") : nullptr;
    jobject loader = get_loader ? current->CallObjectMethod(ctx, get_loader) : nullptr;
    jclass loader_class = loader ? current->GetObjectClass(loader) : nullptr;
    jmethodID load_class = loader_class ? current->GetMethodID(loader_class, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;") : nullptr;
    jstring class_name = load_class ? current->NewStringUTF(dotted_name) : nullptr;
    auto found = static_cast<jclass>(class_name ? current->CallObjectMethod(loader, load_class, class_name) : nullptr);
    if (current->ExceptionCheck())
        current->ExceptionClear();
    jclass result = nullptr;
    if (found) {
        result = static_cast<jclass>(current->NewGlobalRef(found));
        current->DeleteLocalRef(found);
        const std::lock_guard lock(mutex);
        classes[dotted_name] = result;
    }
    if (class_name)
        current->DeleteLocalRef(class_name);
    if (loader_class)
        current->DeleteLocalRef(loader_class);
    if (loader)
        current->DeleteLocalRef(loader);
    if (context_class)
        current->DeleteLocalRef(context_class);
    current->DeleteLocalRef(ctx);
    return result;
}

void show_toast(const char *message) {
    JNIEnv *current = env();
    jobject ctx = context();
    if (!current || !ctx)
        return;
    if (jclass helper = app_class(current, "com.sbro.emucorev.core.HostToast")) {
        jmethodID show = current->GetStaticMethodID(helper, "show", "(Landroid/content/Context;Ljava/lang/String;)V");
        if (show) {
            jstring text = current->NewStringUTF(message);
            current->CallStaticVoidMethod(helper, show, ctx, text);
            current->DeleteLocalRef(text);
        }
        if (current->ExceptionCheck())
            current->ExceptionClear();
    }
    current->DeleteLocalRef(ctx);
}

} // namespace ecv::android_jni

#endif
