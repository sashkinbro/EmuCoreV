// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import com.sbro.emucorev.ui.theme.style.rememberWaitingClock
import com.sbro.emucorev.core.AppMotion
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.size

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.composed
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Row
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.BlendMode
import androidx.compose.ui.graphics.CompositingStrategy
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.rotate
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.sin

/**
 * The app's loading mark: the V inside a dial of ticks that light up in turn, two comet arcs turning against each
 * other, two shimmering frames, orbiting sparks and a soft glow, with the wordmark lighting up letter by letter.
 * Everything is drawn from one clock in the draw phase, so it costs no recomposition. Small sizes drop the fine
 * detail (ticks, sparks, wordmark letters stay) so the mark stays readable.
 */
@Composable
fun PremiumLoadingAnimation(
    modifier: Modifier = Modifier,
    size: Dp = 64.dp,
    color: Color = MaterialTheme.colorScheme.primary
) {
    // One master clock in seconds; every part derives its motion from it.
    val clock = if (AppMotion.off) rememberWaitingClock(12f) else rememberInfiniteTransition(label = "EmuCoreVLoading").animateFloat(
        initialValue = 0f,
        targetValue = 12f,
        animationSpec = infiniteRepeatable(tween(12_000, easing = LinearEasing), RepeatMode.Restart),
        label = "loaderClock"
    )
    val accent = MaterialTheme.colorScheme.tertiary
    val detailed = size >= 48.dp
    val word = "EMUCOREV"

    Column(
        modifier = modifier,
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(if (detailed) 28.dp else 12.dp)
    ) {
        if (detailed) {
            Row {
                word.forEachIndexed { index, letter ->
                    Text(
                        text = letter.toString(),
                        style = MaterialTheme.typography.headlineSmall.copy(
                            fontWeight = FontWeight.ExtraBold,
                            letterSpacing = 6.sp,
                            color = color
                        ),
                        modifier = Modifier.graphicsLayer {
                            // A light wave runs along the letters.
                            val wave = sin((clock.value * 2.4f - index * 0.45f).toDouble()).toFloat()
                            alpha = 0.35f + 0.65f * ((wave + 1f) / 2f)
                            translationY = -wave.coerceAtLeast(0f) * 2.dp.toPx()
                        }
                    )
                }
            }
        }

        Box(modifier = Modifier.size(size * 1.75f), contentAlignment = Alignment.Center) {
            Canvas(modifier = Modifier.matchParentSize()) {
                val t = clock.value
                val c = center
                val r = this.size.minDimension / 2f
                val dial = r * 0.92f

                // Soft breathing glow.
                val breath = 0.5f + 0.5f * sin(t * 2.6f)
                drawCircle(
                    brush = Brush.radialGradient(
                        listOf(color.copy(alpha = 0.22f + 0.18f * breath), Color.Transparent),
                        center = c,
                        radius = r
                    ),
                    radius = r,
                    center = c
                )

                // Dial: ticks light up one after another around the ring.
                if (detailed) {
                    val ticks = 36
                    val head = (t * 18f) % ticks
                    for (i in 0 until ticks) {
                        val behind = ((head - i) % ticks + ticks) % ticks
                        val lit = (1f - behind / 10f).coerceIn(0f, 1f)
                        val a = (i * 360f / ticks - 90f) * (PI.toFloat() / 180f)
                        val long = i % 3 == 0
                        val inner = dial - (if (long) r * 0.1f else r * 0.06f)
                        drawLine(
                            color = (if (lit > 0.6f) accent else color).copy(alpha = 0.18f + 0.8f * lit),
                            start = Offset(c.x + cos(a) * inner, c.y + sin(a) * inner),
                            end = Offset(c.x + cos(a) * dial, c.y + sin(a) * dial),
                            strokeWidth = (if (long) 2.2f else 1.4f).dp.toPx(),
                            cap = StrokeCap.Round
                        )
                    }
                }

                // Two comet arcs turning against each other.
                val arcR = r * (if (detailed) 0.74f else 0.86f)
                val arcW = (if (detailed) 3.2f else 2.6f).dp.toPx()
                drawCircle(color.copy(alpha = 0.12f), radius = arcR, center = c, style = Stroke(arcW))
                for ((speed, sweep, tint) in listOf(Triple(140f, 110f, color), Triple(-95f, 70f, accent))) {
                    val start = (t * speed) % 360f
                    rotate(start, c) {
                        drawArc(
                            brush = Brush.sweepGradient(
                                0f to Color.Transparent,
                                sweep / 360f to tint,
                                1f to Color.Transparent,
                                center = c
                            ),
                            startAngle = 0f,
                            sweepAngle = sweep,
                            useCenter = false,
                            topLeft = Offset(c.x - arcR, c.y - arcR),
                            size = Size(arcR * 2, arcR * 2),
                            style = Stroke(arcW, cap = StrokeCap.Round)
                        )
                        // Bright head of the comet.
                        val ha = sweep * (PI.toFloat() / 180f)
                        drawCircle(tint, radius = arcW * 0.9f, center = Offset(c.x + cos(ha) * arcR, c.y + sin(ha) * arcR))
                    }
                }

                // Two shimmering rounded frames.
                for ((scale, speed, width) in listOf(Triple(0.5f, 55f, 2.6f), Triple(0.38f, -100f, 1.8f))) {
                    val half = r * scale
                    rotate((t * speed) % 360f, c) {
                        drawRoundRect(
                            brush = Brush.sweepGradient(
                                listOf(color.copy(alpha = 0.9f), accent.copy(alpha = 0.5f), color.copy(alpha = 0.15f), color.copy(alpha = 0.9f)),
                                center = c
                            ),
                            topLeft = Offset(c.x - half, c.y - half),
                            size = Size(half * 2, half * 2),
                            cornerRadius = CornerRadius(half * 0.32f),
                            style = Stroke(width.dp.toPx())
                        )
                    }
                }

                // Sparks orbiting between the comet arcs and the dial.
                if (detailed) {
                    for (k in 0 until 3) {
                        val orbit = r * (0.82f + 0.025f * k)
                        val a0 = t * (1.6f - k * 0.35f) + k * 2.1f
                        for (trail in 0 until 6) {
                            val a = a0 - trail * 0.09f
                            drawCircle(
                                color = (if (k == 1) accent else Color.White).copy(alpha = 0.75f * (1f - trail / 6f)),
                                radius = (2.2f - trail * 0.3f).dp.toPx().coerceAtLeast(0.5f),
                                center = Offset(c.x + cos(a) * orbit, c.y + sin(a) * orbit)
                            )
                        }
                    }
                }
            }

            // The V, with a gentle pulse and a shine that passes over it.
            Text(
                text = "V",
                style = MaterialTheme.typography.headlineLarge.copy(fontWeight = FontWeight.Black, color = color),
                modifier = Modifier
                    .graphicsLayer {
                        val pulse = 1f + 0.06f * sin(clock.value * 2.6f)
                        val base = size.toPx() / 64.dp.toPx() * 1.35f
                        scaleX = pulse * base
                        scaleY = pulse * base
                        compositingStrategy = CompositingStrategy.Offscreen
                    }
                    .drawWithContent {
                        drawContent()
                        val phase = (clock.value * 0.5f) % 1.6f - 0.3f
                        val x = this.size.width * phase
                        drawRect(
                            brush = Brush.linearGradient(
                                listOf(Color.Transparent, Color.White.copy(alpha = 0.85f), Color.Transparent),
                                start = Offset(x - this.size.width * 0.35f, 0f),
                                end = Offset(x + this.size.width * 0.35f, this.size.height)
                            ),
                            blendMode = BlendMode.SrcAtop
                        )
                    }
            )
        }
    }
}


fun Modifier.shimmer(
    showShimmer: Boolean = true
): Modifier = composed {
    val infiniteTransition = rememberInfiniteTransition(label = "shimmer")
    val translateAnimation = infiniteTransition.animateFloat(
        initialValue = -800f,
        targetValue = 1600f,
        animationSpec = infiniteRepeatable(
            animation = tween(AppMotion.loopMillis(1500), easing = LinearEasing),
            repeatMode = RepeatMode.Restart
        ),
        label = "shimmerTranslate"
    )

    if (showShimmer) {
        val shimmerColors = listOf(
            MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.5f),
            MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.9f),
            MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.5f),
        )

        // The sweep is read while drawing, so each frame only redraws the gradient instead of recomposing this
        // modifier (and rebuilding its colour list) for every frame the skeleton is on screen.
        this.background(MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.3f))
            .drawBehind {
                val shift = translateAnimation.value
                drawRect(
                    Brush.linearGradient(
                        colors = shimmerColors,
                        start = Offset(shift, shift),
                        end = Offset(shift + 400f, shift + 400f)
                    )
                )
            }
    } else {
        this
    }
}
