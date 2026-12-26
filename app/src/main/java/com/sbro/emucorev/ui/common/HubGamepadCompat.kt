// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import android.view.KeyEvent
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.rememberUpdatedState
import com.sbro.emucorev.core.LocalTvUiEnvironment

/** The shoulder buttons of a gamepad step through the tabs of a page in the TV interface; elsewhere they do nothing. */
internal object ShoulderButtons {
    private val handlers = ArrayList<(next: Boolean) -> Unit>()

    fun add(handler: (Boolean) -> Unit) {
        handlers += handler
    }

    fun remove(handler: (Boolean) -> Unit) {
        handlers -= handler
    }

    /** Whether the press was for the tabs; the last page to come has them. */
    fun handle(event: KeyEvent): Boolean {
        val next = when (event.keyCode) {
            KeyEvent.KEYCODE_BUTTON_L1 -> false
            KeyEvent.KEYCODE_BUTTON_R1 -> true
            else -> return false
        }
        val handler = handlers.lastOrNull() ?: return false
        if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) handler(next)
        return true
    }
}

@Composable
fun ProvideGamepadShoulderActions(
    enabled: Boolean = true,
    onPrevious: () -> Unit,
    onNext: () -> Unit
) {
    if (!enabled || !LocalTvUiEnvironment.current.enabled) return
    val previous by rememberUpdatedState(onPrevious)
    val next by rememberUpdatedState(onNext)
    DisposableEffect(Unit) {
        val handler: (Boolean) -> Unit = { if (it) next() else previous() }
        ShoulderButtons.add(handler)
        onDispose { ShoulderButtons.remove(handler) }
    }
}
