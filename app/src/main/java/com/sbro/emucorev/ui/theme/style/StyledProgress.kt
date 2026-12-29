// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.theme.style

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.progressSemantics
import androidx.compose.material3.ProgressIndicatorDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.State
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.semantics.ProgressBarRangeInfo
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.progressBarRangeInfo
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.core.AppMotion
import androidx.compose.material3.CircularProgressIndicator as M3CircularProgressIndicator
import androidx.compose.material3.LinearProgressIndicator as M3LinearProgressIndicator

/*
 * Material's progress signs as they are, except with animations switched off: the ones that only say "working" then
 * keep moving by their own clock, because a still one looks like a hang. Bars and circles with a value are Material's.
 */

@Composable
fun LinearProgressIndicator(
    progress: () -> Float,
    modifier: Modifier = Modifier,
    color: Color = ProgressIndicatorDefaults.linearColor,
    trackColor: Color = ProgressIndicatorDefaults.linearTrackColor
) = M3LinearProgressIndicator(progress = progress, modifier = modifier, color = color, trackColor = trackColor)

@Composable
fun LinearProgressIndicator(
    modifier: Modifier = Modifier,
    color: Color = ProgressIndicatorDefaults.linearColor,
    trackColor: Color = ProgressIndicatorDefaults.linearTrackColor
) {
    if (!AppMotion.off) {
        M3LinearProgressIndicator(modifier = modifier, color = color, trackColor = trackColor)
        return
    }
    val clock = rememberWaitingClock(2f)
    Canvas(modifier.size(LINE_WIDTH, LINE_HEIGHT).progressSemantics()) {
        val radius = CornerRadius(size.height / 2)
        val part = size.width * 0.35f
        drawRoundRect(trackColor, cornerRadius = radius)
        // There and back, in one second each.
        val way = clock.value.let { if (it < 1f) it else 2f - it }
        drawRoundRect(color, Offset((size.width - part) * way, 0f), Size(part, size.height), radius)
    }
}

@Composable
fun CircularProgressIndicator(
    modifier: Modifier = Modifier,
    color: Color = ProgressIndicatorDefaults.circularColor,
    strokeWidth: Dp = ProgressIndicatorDefaults.CircularStrokeWidth
) {
    if (!AppMotion.off) {
        M3CircularProgressIndicator(modifier = modifier, color = color, strokeWidth = strokeWidth)
        return
    }
    val clock = rememberWaitingClock(1f)
    M3CircularProgressIndicator(
        progress = { 0.7f },
        modifier = modifier
            .graphicsLayer { rotationZ = clock.value * 360f }
            .clearAndSetSemantics { progressBarRangeInfo = ProgressBarRangeInfo.Indeterminate },
        color = color,
        strokeWidth = strokeWidth,
        trackColor = Color.Transparent
    )
}

@Composable
fun CircularProgressIndicator(
    progress: () -> Float,
    modifier: Modifier = Modifier,
    color: Color = ProgressIndicatorDefaults.circularColor,
    strokeWidth: Dp = ProgressIndicatorDefaults.CircularStrokeWidth,
    trackColor: Color = ProgressIndicatorDefaults.circularDeterminateTrackColor
) = M3CircularProgressIndicator(
    progress = progress, modifier = modifier, color = color, strokeWidth = strokeWidth, trackColor = trackColor
)

/** Seconds from 0 to [period] over and over, whatever the speed of animations is: for signs that something goes on. */
@Composable
internal fun rememberWaitingClock(period: Float): State<Float> {
    val clock = remember { mutableFloatStateOf(0f) }
    LaunchedEffect(period) {
        val start = withFrameNanos { it }
        while (true) withFrameNanos { clock.floatValue = ((it - start) / 1_000_000_000.0 % period).toFloat() }
    }
    return clock
}

private val LINE_WIDTH = 240.dp
private val LINE_HEIGHT = 4.dp
