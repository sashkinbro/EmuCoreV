// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import androidx.compose.runtime.getValue
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.platform.LocalLayoutDirection
import com.sbro.emucorev.core.LocalTvUiEnvironment
import androidx.compose.material3.MaterialTheme
import androidx.compose.foundation.border
import androidx.compose.runtime.rememberUpdatedState
import androidx.annotation.IntRange
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderColors
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.SliderState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier

/**
 * Value-driven slider on top of the SliderState overload. Same behaviour as the legacy
 * Slider(value, ...) overload: the state is recreated when steps/valueRange change and always
 * follows the incoming [value].
 */
@Composable
fun SyncedSlider(
    value: Float,
    onValueChange: (Float) -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    valueRange: ClosedFloatingPointRange<Float> = 0f..1f,
    @IntRange(from = 0) steps: Int = 0,
    onValueChangeFinished: (() -> Unit)? = null,
    colors: SliderColors = SliderDefaults.colors(),
    interactionSource: MutableInteractionSource = remember { MutableInteractionSource() }
) {
    val state = remember(steps, valueRange) { SliderState(value, steps, valueRange) }
    state.value = value
    if (!LocalTvUiEnvironment.current.enabled) {
        Slider(
            state = state,
            onValueChange = onValueChange,
            modifier = modifier,
            enabled = enabled,
            onValueChangeFinished = onValueChangeFinished,
            colors = colors,
            interactionSource = interactionSource
        )
        return
    }
    val focus = rememberControlFocus()
    val rightToLeft = LocalLayoutDirection.current == LayoutDirection.Rtl
    val step by rememberUpdatedState { right: Boolean ->
        if (enabled) {
            val size = (valueRange.endInclusive - valueRange.start) / if (steps > 0) steps + 1 else REMOTE_STEPS
            onValueChange((value + if (right != rightToLeft) size else -size).coerceIn(valueRange))
            onValueChangeFinished?.invoke()
        }
    }
    val frame = focus.border(own = null, container = Color.Unspecified, content = Color.Unspecified)
    Slider(
        state = state,
        onValueChange = onValueChange,
        modifier = modifier.then(focus.watch).tvChosen(true).remoteSteps { step(it) },
        enabled = enabled,
        onValueChangeFinished = onValueChangeFinished,
        colors = colors,
        interactionSource = interactionSource,
        thumb = {
            SliderDefaults.Thumb(
                interactionSource = interactionSource,
                colors = if (frame == null) colors else colors.copy(thumbColor = MaterialTheme.colorScheme.onSurface),
                enabled = enabled
            )
        },
        track = { sliderState ->
            SliderDefaults.Track(
                sliderState = sliderState,
                modifier = if (frame == null) Modifier else Modifier.border(frame, CircleShape),
                colors = colors,
                enabled = enabled
            )
        }
    )
}

/** Presses that take a slider without steps of its own from one end to the other. */
private const val REMOTE_STEPS = 50
