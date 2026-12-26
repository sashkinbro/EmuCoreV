// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

object NativeLib {
    /** The context native callbacks resolve: the running Activity, else the Application. */
    external fun setContext(context: android.content.Context)
    external fun onTrimMemory(level: Int)
    external fun prepareFrontend(): Boolean
    external fun init(runtimePath: String, vitaPath: String): Boolean
    external fun isInitialized(): Boolean
    external fun refreshAppsList()
    external fun setKeyboardMousePadState(
        padIndex: Int,
        buttons: Int,
        leftX: Float,
        leftY: Float,
        rightX: Float,
        rightY: Float
    )
    /** Silence verbose upstream spdlog in release (see native_lib_bridge.cpp). */
    external fun applyReleaseLogging()
}
