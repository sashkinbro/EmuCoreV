// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.input

import android.view.KeyEvent
import android.view.MotionEvent
import android.view.Window
import java.lang.reflect.Proxy
import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** What a waiting dialog does not take reaches the window's own callback: the same event, once, with its answer. */
@RunWith(RobolectricTestRunner::class)
@Config(manifest = Config.NONE, sdk = [35])
class DialogInputCallbackTest {
    @Test fun inputIsPassedOnUnchanged() {
        val seen = mutableListOf<Pair<String, Any?>>()
        var answer = true
        val window = Proxy.newProxyInstance(javaClass.classLoader, arrayOf(Window.Callback::class.java)) { _, method, args ->
            seen += method.name to args?.firstOrNull()
            if (method.returnType == Boolean::class.javaPrimitiveType) answer else null
        } as Window.Callback
        val callback = DialogInputCallback(window)
        val key = KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_BUTTON_A)
        val motion = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 1f, 2f, 0)
        for (expected in listOf(true, false)) {
            answer = expected
            assertEquals(expected, callback.dispatchKeyEvent(key))
            assertEquals(expected, callback.dispatchTouchEvent(motion))
            assertEquals(expected, callback.dispatchGenericMotionEvent(motion))
        }
        val once = listOf("dispatchKeyEvent" to key, "dispatchTouchEvent" to motion, "dispatchGenericMotionEvent" to motion)
        assertEquals(once + once, seen)
        motion.recycle()
    }
}
