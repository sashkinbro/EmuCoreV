// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.emulation

import androidx.compose.runtime.Composable
import androidx.compose.runtime.Stable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue

/** Whether the walkthroughs of the running game are open over it. The game stands still for as long. */
@Stable
internal class GameGuide {
    var isOpen by mutableStateOf(false)
        private set

    fun open() {
        isOpen = true
    }

    fun close() {
        isOpen = false
    }
}

/** They are kept under the title ID, so that they stay when the game is moved or installed again. */
@Composable
internal fun GameGuideHost(guide: GameGuide, gameId: String, gameTitle: String) {
    if (guide.isOpen) GuideReader(gameKey = gameId.ifBlank { gameTitle }, gameTitle = gameTitle, onClose = guide::close)
}
