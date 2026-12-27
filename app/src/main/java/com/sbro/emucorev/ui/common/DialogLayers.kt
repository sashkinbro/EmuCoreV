// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import android.os.Handler

/** An activity that wants to know how long a dialog is on the screen over it. */
internal interface DialogHost {
    fun onDialogShown(shown: Boolean)
}

/**
 * Keeps the display chip within its means while a dialog stands over the in-game menu. The game, the window of the
 * game's controls, the menu, the dimming and the dialog are five layers of the whole screen, and the chip reads them
 * from the memory for every frame. On weaker chips that is too much: the panel went black for a part of the frames.
 * The controls are empty while the menu is open, so the picture of the game is put over them and the chip skips them.
 */
internal class DialogLayers(private val handler: Handler, private val gameOverControls: (Boolean) -> Unit) {
    private var menu = false
    private var dialogs = 0
    private var raised = false
    private val afterFade = Runnable { update() }

    fun onMenuShown(shown: Boolean) {
        menu = shown
        update() // the controls come back with the closing menu: no waiting here
    }

    fun onDialogShown(shown: Boolean) {
        dialogs = (dialogs + if (shown) 1 else -1).coerceAtLeast(0)
        // The window of a closed dialog still fades out: the layer returns when it is gone.
        if (dialogs == 0 && raised) handler.postDelayed(afterFade, FADE_MS) else update()
    }

    private fun update() {
        handler.removeCallbacks(afterFade)
        val raise = menu && dialogs > 0
        if (raise == raised) return
        raised = raise
        gameOverControls(raise)
    }

    internal companion object {
        const val FADE_MS = 400L
    }
}
