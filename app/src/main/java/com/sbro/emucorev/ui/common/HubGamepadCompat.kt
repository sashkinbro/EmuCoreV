// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import androidx.lifecycle.compose.LifecycleResumeEffect
import androidx.compose.ui.platform.LocalInputModeManager
import androidx.compose.ui.input.InputMode
import android.view.KeyEvent
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.rememberUpdatedState
import com.sbro.emucorev.core.LocalTvUiEnvironment

/** The shoulder buttons of a gamepad step through the tabs of a page: in the TV interface, and elsewhere where the page says so. */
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
    /** On a phone or a handheld too, not in the TV interface alone. */
    everywhere: Boolean = false,
    onPrevious: () -> Unit,
    onNext: () -> Unit
) {
    if (!enabled || !(everywhere || LocalTvUiEnvironment.current.enabled)) return
    val inputModeManager = LocalInputModeManager.current
    val previous by rememberUpdatedState(onPrevious)
    val next by rememberUpdatedState(onNext)
    // Only while the screen is in front: a game over it keeps its own buttons.
    LifecycleResumeEffect(Unit) {
        val handler: (Boolean) -> Unit = {
            // After a finger the focus would neither show nor move.
            inputModeManager.requestInputMode(InputMode.Keyboard)
            if (it) next() else previous()
        }
        ShoulderButtons.add(handler)
        onPauseOrDispose { ShoulderButtons.remove(handler) }
    }
}
