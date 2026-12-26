// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.input

import android.view.KeyEvent
import android.view.MotionEvent
import android.view.Window

/** Compose dialogs own a Window, so capture must run before that window dispatches input. */
class RearBindingWindowCallback(
    delegate: Window.Callback,
    private val input: RearTouchInput,
    private val dimensions: () -> Pair<Int, Int>
) : DialogInputCallback(delegate) {
    override fun dispatchKeyEvent(event: KeyEvent): Boolean =
        if (input.capture != null && input.key(event)) true else original.dispatchKeyEvent(event)

    override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean = dispatchMotion(event, original::dispatchGenericMotionEvent)
    override fun dispatchTouchEvent(event: MotionEvent): Boolean = dispatchMotion(event, original::dispatchTouchEvent)

    private fun dispatchMotion(event: MotionEvent, forward: (MotionEvent) -> Boolean): Boolean {
        if (input.capture == null) return forward(event)
        val (width,height) = dimensions()
        val result = input.motion(event,width,height)
        return try { result.consumed || forward(result.event ?: event) } finally { result.event?.recycle() }
    }
}
