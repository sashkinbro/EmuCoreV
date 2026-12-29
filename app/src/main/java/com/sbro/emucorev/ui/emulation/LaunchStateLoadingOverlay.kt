// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.emulation

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.material3.MaterialTheme
import com.sbro.emucorev.ui.theme.style.LinearProgressIndicator
import com.sbro.emucorev.ui.theme.style.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.setValue
import androidx.compose.runtime.remember
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.unit.dp
import androidx.annotation.StringRes
import com.sbro.emucorev.R
import com.sbro.emucorev.core.vita.LaunchStateLoadingState
import com.sbro.emucorev.ui.theme.neon.neonShape

/**
 * One bar from 0 to 100%: the native phases report floors (state.progress); between two reports the bar creeps towards the next phase
 * mark and never reaches it, so an unmeasurable phase is slow motion instead of a second animation. Never moves backwards.
 */
@Composable
private fun easedProgress(state: LaunchStateLoadingState): Float {
    val floor = state.progress
    val target = state.nextMark()
    var shown by remember { mutableFloatStateOf(floor) }
    LaunchedEffect(floor, state.terminal) {
        val started = withFrameNanos { it }
        while (true) {
            val seconds = (withFrameNanos { it } - started) / 1_000_000_000f
            val creep = if (state.terminal) 1f else 1f - kotlin.math.exp(-seconds / 4f) // 4 s time constant of the approach
            shown = maxOf(shown, floor + (target - floor) * 0.9f * creep)
        }
    }
    return if (state.terminal) 1f else maxOf(shown, floor)
}

@Composable
internal fun LaunchStateLoadingOverlay(
    state: LaunchStateLoadingState,
    modifier: Modifier = Modifier,
    indeterminate: Boolean = false,
    showProgress: Boolean = true,
    scrimAlpha: Float = 1f,
    // Vita shell sessions: the pack-built Vita dialog replaces the card. vitaPending only
    // keeps the scrim up while the pack is being read, so the card never flashes first.
    vitaAssets: VitaDialogAssets? = null,
    vitaPending: Boolean = false,
    @StringRes messageRes: Int = R.string.emulation_savestate_startup_loading
) {
    if (!state.active) return
    val shown = easedProgress(state)

    Box(
        modifier = modifier
            .fillMaxSize()
            .background(Color.Black.copy(alpha = scrimAlpha.coerceIn(0f, 1f)))
            .clickable(
                interactionSource = remember { MutableInteractionSource() },
                indication = null
            ) { }
            .testTag("launch_state_loading_overlay"),
        contentAlignment = Alignment.Center
    ) {
        // Vita shell sessions hide the regular card (showProgress = false) but still get the
        // pack-built Vita dialog; other sessions never pass vitaAssets and keep the card.
        if (vitaAssets != null) {
            VitaLoadingDialog(
                assets = vitaAssets,
                message = stringResource(messageRes),
                progress = if (indeterminate) null else shown,
                modifier = Modifier.semantics {
                    if (!indeterminate) stateDescription = "${(shown * 100).toInt()}%"
                }
            )
            return@Box
        }
        if (vitaPending || !showProgress) return@Box
        Surface(
            modifier = Modifier
                .widthIn(max = 420.dp)
                .fillMaxWidth()
                .padding(horizontal = 28.dp)
                .semantics {
                    if (!indeterminate) stateDescription = "${(shown * 100).toInt()}%"
                },
            shape = neonShape(22.dp),
            color = MaterialTheme.colorScheme.surface,
            tonalElevation = 6.dp
        ) {
            Column(
                modifier = Modifier.padding(horizontal = 24.dp, vertical = 22.dp),
                verticalArrangement = Arrangement.spacedBy(16.dp)
            ) {
                Text(
                    text = stringResource(messageRes),
                    style = MaterialTheme.typography.titleMedium,
                    color = MaterialTheme.colorScheme.onSurface
                )
                if (indeterminate) {
                    LinearProgressIndicator(
                        modifier = Modifier.fillMaxWidth().testTag("launch_state_loading_progress")
                    )
                } else LinearProgressIndicator(
                    progress = { shown },
                    modifier = Modifier
                        .fillMaxWidth()
                        .testTag("launch_state_loading_progress")
                )
            }
        }
    }
}
