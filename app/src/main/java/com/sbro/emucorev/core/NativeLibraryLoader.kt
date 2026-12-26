// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import android.content.Context
import android.util.Log
import com.sbro.emucorev.BuildConfig
import com.sbro.emucorev.core.vita.HostActivity

object NativeLibraryLoader {
    private const val TAG = "NativeLibraryLoader"

    @Volatile
    private var loaded = false

    @Volatile
    private var initialized = false

    fun isNativeSessionInitialized(): Boolean {
        return loaded && runCatching { NativeLib.isInitialized() }.getOrDefault(false)
    }

    /**
     * Loads libECV.so. ReLinker (when the app ships it) unpacks the library again if the system failed to install it
     * completely; otherwise the plain loader runs.
     */
    fun loadCoreLibrary(context: Context) {
        try {
            val classLoader = context.classLoader
            val relinkClass = classLoader.loadClass("com.getkeepsafe.relinker.ReLinker")
            val relinkListenerClass = classLoader.loadClass("com.getkeepsafe.relinker.ReLinker\$LoadListener")
            val contextClass = classLoader.loadClass("android.content.Context")
            val stringClass = classLoader.loadClass("java.lang.String")

            val relinkInstance = relinkClass.getDeclaredMethod("force").invoke(null)
            relinkInstance.javaClass.getDeclaredMethod(
                "loadLibrary", contextClass, stringClass, stringClass, relinkListenerClass
            ).invoke(relinkInstance, context, "ECV", null, null)
        } catch (_: Throwable) {
            System.loadLibrary("ECV")
        }
    }

    fun ensureLoaded(context: Context) {
        val appContext = context.applicationContext
        if (!loaded) {
            synchronized(this) {
                if (!loaded) {
                    loadCoreLibrary(appContext)
                    // Never replace a live Activity context with the application context: native
                    // callbacks (save-state progress / frame readiness) resolve their Activity
                    // through it, and an app-startup pre-warm racing Emulator.onCreate used to
                    // leave them calling methods on the Application (B007).
                    if (context is HostActivity) NativeLib.setContext(context)
                    else if (HostActivity.mSingleton == null) NativeLib.setContext(appContext)
                    HostBatteryMonitor.start(appContext)
                    loaded = true
                }
            }
        }
        if (!initialized) {
            synchronized(this) {
                if (!initialized) {
                    AppStartup.awaitReady()
                    if (EmulatorStorage.isStorageUnavailable(appContext)) {
                        // Do not let the core create a Vita tree on a fallback root; a later call
                        // retries once the selected storage is back.
                        Log.w(TAG, "Selected storage is unavailable; native init deferred")
                        return@synchronized
                    }
                    EmulatorStorage.prepareRuntime(appContext)
                    VitaCoreConfigRepository(appContext).ensureDefaultsPersisted()
                    if (!NativeLib.prepareFrontend()) {
                        Log.e(TAG, "NativeLib.prepareFrontend() failed")
                    }
                    if (!NativeLib.isInitialized()) {
                        val runtimePath = EmulatorStorage.runtimeRoot(appContext).absolutePath
                        val vitaPath = EmulatorStorage.vitaRoot(appContext).absolutePath
                        if (!NativeLib.init(runtimePath, vitaPath)) {
                            Log.e(TAG, "NativeLib.init(runtime='$runtimePath', vita='$vitaPath') failed")
                            return@synchronized
                        }
                    }
                    initialized = true
                }
            }
        }
        // Silence verbose upstream spdlog (flush_on trace) in release. Debug
        // keeps full logs. Cheap + idempotent, safe to re-apply on every call.
        if (!BuildConfig.DEBUG) {
            val _ = runCatching { NativeLib.applyReleaseLogging() }
        }
    }
}
