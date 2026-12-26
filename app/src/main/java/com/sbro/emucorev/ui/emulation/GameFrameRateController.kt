// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.emulation

import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.Stable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import com.sbro.emucorev.core.GameFrameRate
import com.sbro.emucorev.core.GameFrameRateMode
import com.sbro.emucorev.core.vita.Emulator
import com.sbro.emucorev.ui.common.GameFrameRateMenuState
import com.sbro.emucorev.ui.common.GameFrameRateUi
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** The in-game menu's frame-rate row for the running title: what it shows, and switching it live. */
@Stable
class GameFrameRateController internal constructor(
    private val activity: Emulator,
    private val gameId: String,
    private val scope: CoroutineScope
) {
    var state by mutableStateOf(GameFrameRateMenuState())
        private set

    /** Reads the saved mode, the patch badge and the last outcome again (the boot writes the outcome late). */
    internal suspend fun refresh() {
        if (state.busy || !GameFrameRate.isValidTitleId(gameId)) return
        state = withContext(Dispatchers.IO) {
            state.copy(
                available = true,
                mode = GameFrameRate.mode(activity, gameId),
                patched = gameId in GameFrameRate.patchedTitles(activity),
                outcome = GameFrameRate.lastOutcome(activity, gameId)
            )
        }
    }

    /** Saves the mode for the title, fetches the patch list if it is needed, and applies the mode without a restart. */
    fun select(mode: GameFrameRateMode) {
        if (!state.available || state.busy) return
        state = state.copy(mode = mode, busy = true, downloadFailed = false, outcome = null)
        scope.launch {
            var failed = false
            var patched = state.patched
            try {
                withContext(Dispatchers.IO) { GameFrameRate.setMode(activity, gameId, mode) }
                if (GameFrameRateUi.needsPatchlist(mode, withContext(Dispatchers.IO) { GameFrameRate.hasPatchlist(activity) })) {
                    state = state.copy(downloading = true)
                    failed = GameFrameRate.downloadPatchlist(activity).isFailure
                    patched = withContext(Dispatchers.IO) { gameId in GameFrameRate.patchedTitles(activity) }
                }
                val code = withContext(Dispatchers.Default) { activity.setFrameRateMode(GameFrameRateUi.fps(mode)) }
                state = state.copy(patched = patched, downloadFailed = failed, outcome = GameFrameRateUi.outcomeOfLiveResult(code))
            } finally {
                state = state.copy(busy = false, downloading = false)
            }
        }
    }
}

@Composable
internal fun rememberGameFrameRateController(activity: Emulator, gameId: String, menuOpen: Boolean): GameFrameRateController {
    val scope = rememberCoroutineScope()
    val controller = remember(activity, gameId) { GameFrameRateController(activity, gameId, scope) }
    LaunchedEffect(controller, menuOpen) {
        if (menuOpen) controller.refresh()
    }
    return controller
}
