// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import androidx.annotation.StringRes
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.FilterChip
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.R
import com.sbro.emucorev.core.GameFrameRateMode
import com.sbro.emucorev.core.GameFrameRateOutcome
import com.sbro.emucorev.ui.theme.neon.neonChipShape
import com.sbro.emucorev.ui.theme.neon.neonShape

/** What the in-game menu shows for the running game's frame-rate mode. */
data class GameFrameRateMenuState(
    /** False until the running title is known (and for anything that is not a game title). */
    val available: Boolean = false,
    val mode: GameFrameRateMode = GameFrameRateMode.DEFAULT,
    /** The downloaded patch list has a frame-rate patch for this title. */
    val patched: Boolean = false,
    val busy: Boolean = false,
    val downloading: Boolean = false,
    val downloadFailed: Boolean = false,
    val outcome: GameFrameRateOutcome? = null
)

object GameFrameRateUi {
    /** Frame rate passed to Emulator.setFrameRateMode: 0 is the game's own rate. */
    fun fps(mode: GameFrameRateMode): Int = when (mode) {
        GameFrameRateMode.DEFAULT -> 0
        GameFrameRateMode.FPS_30 -> 30
        GameFrameRateMode.FPS_60 -> 60
    }

    /** Emulator.setFrameRateMode result: 1 patch, 2 vblank hack, 3 presentation cap; 0 own rate and -1 no game show nothing. */
    fun outcomeOfLiveResult(code: Int): GameFrameRateOutcome? = when (code) {
        1 -> GameFrameRateOutcome.PATCH
        2 -> GameFrameRateOutcome.HACK
        3 -> GameFrameRateOutcome.LIMIT
        else -> null
    }

    /** A boot outcome only describes the mode it was written for; the game's own rate needs no explanation. */
    fun visibleOutcome(mode: GameFrameRateMode, outcome: GameFrameRateOutcome?): GameFrameRateOutcome? =
        outcome.takeIf { mode != GameFrameRateMode.DEFAULT }

    @StringRes
    fun outcomeText(outcome: GameFrameRateOutcome): Int = when (outcome) {
        GameFrameRateOutcome.PATCH -> R.string.game_frame_rate_result_patch
        GameFrameRateOutcome.HACK -> R.string.game_frame_rate_result_hack
        GameFrameRateOutcome.LIMIT -> R.string.game_frame_rate_result_limit
    }

    /** The patch list must be fetched first when a fixed rate is chosen and none has been downloaded yet. */
    fun needsPatchlist(mode: GameFrameRateMode, hasPatchlist: Boolean): Boolean =
        mode != GameFrameRateMode.DEFAULT && !hasPatchlist
}

/** The three choices (game default / 30 / 60) as chips; 30 and 60 carry a "patch" badge when the game has one. */
@Composable
fun GameFrameRateChips(
    selected: GameFrameRateMode,
    patched: Boolean,
    enabled: Boolean = true,
    onSelected: (GameFrameRateMode) -> Unit
) {
    GameFrameRateMode.entries.forEach { mode ->
        FilterChip(
            colors = premiumFilterChipColors(),
            shape = neonChipShape(),
            selected = selected == mode,
            enabled = enabled,
            onClick = { if (mode != selected) onSelected(mode) },
            label = {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    Text(
                        if (mode == GameFrameRateMode.DEFAULT) {
                            stringResource(R.string.game_frame_rate_default)
                        } else {
                            stringResource(R.string.settings_frame_limit_value, GameFrameRateUi.fps(mode))
                        }
                    )
                    if (patched && mode != GameFrameRateMode.DEFAULT) GameFrameRatePatchBadge()
                }
            }
        )
    }
}

@Composable
private fun GameFrameRatePatchBadge() {
    Surface(
        shape = neonShape(6.dp),
        color = MaterialTheme.colorScheme.tertiary.copy(alpha = 0.22f),
        contentColor = MaterialTheme.colorScheme.tertiary
    ) {
        Text(
            text = stringResource(R.string.game_frame_rate_patch_badge),
            style = MaterialTheme.typography.labelSmall.copy(fontWeight = FontWeight.Bold),
            modifier = Modifier.padding(horizontal = 6.dp, vertical = 1.dp)
        )
    }
}
