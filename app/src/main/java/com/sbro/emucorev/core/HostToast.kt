// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import android.content.Context
import android.os.Handler
import android.os.Looper
import android.widget.Toast

/** Called from native code (ecv::android_jni::show_toast); keep the signature in sync. */
object HostToast {
    @JvmStatic
    fun show(context: Context, message: String) {
        Handler(Looper.getMainLooper()).post {
            Toast.makeText(context.applicationContext, message, Toast.LENGTH_LONG).show()
        }
    }
}
