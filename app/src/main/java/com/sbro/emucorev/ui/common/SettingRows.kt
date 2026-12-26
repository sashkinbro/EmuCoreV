// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.runtime.getValue
import androidx.compose.ui.layout.positionInWindow
import androidx.compose.ui.layout.boundsInWindow
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.focus.FocusDirection
import androidx.compose.runtime.remember
import androidx.compose.foundation.focusGroup
import androidx.compose.ui.graphics.Shape
import androidx.compose.foundation.focusable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.layout.Layout
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.core.LocalTvUiEnvironment

/**
 * A setting's name and the choices for it, in this order. The choices go under the name; on a TV they go
 * beside it, so more settings fit on the screen and the remote steps from choices straight to choices.
 */
@Composable
internal fun NameAndChoices(spacing: Dp, modifier: Modifier = Modifier, content: @Composable () -> Unit) {
    if (!LocalTvUiEnvironment.current.enabled) {
        Column(modifier, verticalArrangement = Arrangement.spacedBy(spacing)) { content() }
        return
    }
    Layout(content, modifier.tvFocusGroup(deep = true)) { measurables, constraints ->
        val width = constraints.maxWidth
        val loose = constraints.copy(minWidth = 0, minHeight = 0)
        val beside = measurables.size == 2 && width >= MIN_WIDTH_BESIDE.roundToPx()
        if (beside) {
            val nameWidth = (width * NAME_SHARE).toInt()
            val name = measurables[0].measure(loose.copy(maxWidth = nameWidth))
            val choices = measurables[1].measure(loose.copy(maxWidth = width - nameWidth))
            val height = maxOf(name.height, choices.height)
            layout(width, height) {
                name.placeRelative(0, (height - name.height) / 2)
                choices.placeRelative(nameWidth, (height - choices.height) / 2)
            }
        } else {
            val placeables = measurables.map { it.measure(loose) }
            val gap = spacing.roundToPx()
            layout(width, placeables.sumOf { it.height } + gap * (placeables.size - 1).coerceAtLeast(0)) {
                var y = 0
                placeables.forEach {
                    it.placeRelative(0, y)
                    y += it.height + gap
                }
            }
        }
    }
}

/**
 * The focus on a setting's name, which a long press resets. With a remote the name would be one more stop
 * before every choice, so there the help button takes both over.
 */
@Composable
internal fun Modifier.nameFocus(helpText: String?): Modifier =
    if (LocalTvUiEnvironment.current.enabled && helpText != null) focusProperties { canFocus = false } else focusText()

/**
 * A card that is only read: on a TV the remote stops at it, the page would not scroll through such cards
 * otherwise. It leaves a card longer than the screen only after its end: until then up and down find
 * nowhere to go, and that scrolls the page.
 */
@Composable
internal fun Modifier.tvReadable(shape: Shape): Modifier {
    if (!LocalTvUiEnvironment.current.enabled) return this
    val hidden = remember { HiddenPart() }
    return onGloballyPositioned { place ->
        val seen = place.boundsInWindow()
        val top = place.positionInWindow().y
        hidden.above = seen.top - top
        hidden.below = top + place.size.height - seen.bottom
    }
        .focusProperties {
            onExit = {
                val more = when (requestedFocusDirection) {
                    FocusDirection.Up -> hidden.above
                    FocusDirection.Down -> hidden.below
                    else -> 0f
                }
                if (more > 1f) cancelFocusChange()
            }
        }
        .focusGroup()
        .focusFrame(shape)
        .focusable()
}

/** How much of a card is past the edges of the page, in pixels. */
private class HiddenPart {
    var above = 0f
    var below = 0f
}

/** On a TV the card of a slider is no stop either: up and down come to the slider in it. */
@Composable
internal fun Modifier.sliderCardFocus(focus: SliderFocus): Modifier =
    if (LocalTvUiEnvironment.current.enabled) sliderGroup(focus).focusProperties { canFocus = false } else this

/** Whether the focus is on a slider or on its help. */
internal class SliderFocus {
    var inside by mutableStateOf(false)
}

/** Holds a slider and its help, see [sliderHelp]. */
internal fun Modifier.sliderGroup(focus: SliderFocus): Modifier =
    onFocusChanged { focus.inside = it.hasFocus }.tvFocusGroup()

/**
 * The help of a slider is a step up from it. On the way down it would be a stop of its own before some sliders
 * and not before others, depending on how long the name is.
 */
@Composable
internal fun Modifier.sliderHelp(focus: SliderFocus, enabled: Boolean = true): Modifier =
    if (LocalTvUiEnvironment.current.enabled) focusProperties { canFocus = focus.inside || !enabled } else this

/** Left and right of a remote move the slider in the same steps as a gamepad does. */
@Composable
internal fun Modifier.remoteSteps(onStep: (right: Boolean) -> Unit): Modifier {
    if (!LocalTvUiEnvironment.current.enabled) return this
    return onPreviewKeyEvent { event ->
        val right = when (event.key) {
            Key.DirectionRight -> true
            Key.DirectionLeft -> false
            else -> return@onPreviewKeyEvent false
        }
        if (event.type == KeyEventType.KeyDown) onStep(right)
        true
    }
}

private const val NAME_SHARE = 0.36f
private val MIN_WIDTH_BESIDE = 560.dp
