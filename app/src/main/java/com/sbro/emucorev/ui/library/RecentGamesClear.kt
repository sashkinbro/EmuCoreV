// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.library

import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.FastOutLinearInEasing
import androidx.compose.animation.core.FastOutSlowInEasing
import androidx.compose.animation.core.FiniteAnimationSpec
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.tween
import androidx.compose.foundation.lazy.LazyItemScope
import androidx.compose.runtime.Composable
import androidx.compose.runtime.Stable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.PointerEventPass
import androidx.compose.ui.input.pointer.changedToDown
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.unit.IntOffset
import com.sbro.emucorev.core.AppMotion
import com.sbro.emucorev.core.MotionKind
import com.sbro.emucorev.core.motionDelay
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.withTimeoutOrNull

/**
 * How the row of recent games goes when it is cleared: the covers leave one after another, the title follows them, and
 * the library below glides up into the free place.
 *
 * The games are forgotten at once and only their pictures stay for the way out. So nothing depends on the animation
 * coming to its end: the screen may be turned or left, the app closed, another game started in the middle of it.
 */
@Stable
internal class RecentGamesClear<T>(private val scope: CoroutineScope) {
    /** The games on their way out. */
    private var leaving by mutableStateOf<List<T>?>(null)

    /** From the answer in the window until the library below stands still. */
    var running by mutableStateOf(false)
        private set

    private val progress = Animatable(0f)
    private var focused = false

    /** What the row shows: [now] is what is remembered. */
    fun shown(now: List<T>): List<T> = leaving ?: now

    /** [onFocusLost] gives the focus of a gamepad a new place if it stood in the row. */
    fun start(now: () -> List<T>, onClear: () -> Unit, onFocusLost: () -> Unit) {
        if (running) return
        val games = now()
        onClear()
        if (games.isEmpty()) return
        leaving = games
        running = true
        scope.launch {
            progress.animateTo(
                targetValue = 1f,
                animationSpec = tween(
                    durationMillis = AppMotion.millis(MotionKind.SCREENS, LEAVE_MILLIS),
                    // The question closes first.
                    delayMillis = AppMotion.millis(MotionKind.WINDOWS, DIALOG_MILLIS),
                    easing = LinearEasing
                )
            )
            // A slow storage must not bring the covers back for a moment.
            withTimeoutOrNull(SAVED_WITHIN_MILLIS) { snapshotFlow(now).first { it.size < games.size } }
            val hadFocus = focused
            leaving = null
            if (hadFocus) {
                repeat(2) { withFrameNanos { } }
                try {
                    onFocusLost()
                } catch (_: IllegalStateException) {
                    // Nothing on the screen to give it to.
                }
            }
            motionDelay(MotionKind.SCREENS, GLIDE_MILLIS + 100L)
            progress.snapTo(0f)
            running = false
        }
    }

    /** One cover; [order] is its place among those on the screen. */
    fun cover(order: () -> Int): Modifier = if (leaving == null) Modifier else Modifier.graphicsLayer {
        val place = order().coerceIn(0, LAST_PLACE)
        val own = ((progress.value - place * STEP) / (1f - LAST_PLACE * STEP)).coerceIn(0f, 1f)
        val left = FastOutLinearInEasing.transform(own)
        alpha = 1f - left
        scaleX = 1f - 0.35f * left
        scaleY = scaleX
        translationY = -0.14f * size.height * left
        rotationZ = (if (place % 2 == 0) -5f else 5f) * left
    }

    /** The whole row with its title: it fades when most of the covers are gone, and what is leaving cannot be pressed. */
    fun row(): Modifier {
        val watched = Modifier.onFocusChanged { focused = it.hasFocus }
        if (leaving == null) return watched
        return watched
            .pointerInput(Unit) {
                awaitPointerEventScope {
                    while (true) {
                        // Only the touch itself: the list can still be scrolled from here.
                        awaitPointerEvent(PointerEventPass.Initial).changes.forEach { if (it.changedToDown()) it.consume() }
                    }
                }
            }
            .graphicsLayer { alpha = 1f - ((progress.value - 0.6f) / 0.4f).coerceIn(0f, 1f) }
    }

    fun glide(): FiniteAnimationSpec<IntOffset> =
        tween(AppMotion.millis(MotionKind.SCREENS, GLIDE_MILLIS), easing = FastOutSlowInEasing)

    private companion object {
        const val LEAVE_MILLIS = 520
        const val GLIDE_MILLIS = 340
        const val DIALOG_MILLIS = 120
        const val SAVED_WITHIN_MILLIS = 1_000L
        const val LAST_PLACE = 7
        const val STEP = 0.07f
    }
}

@Composable
internal fun <T> rememberRecentGamesClear(): RecentGamesClear<T> {
    val scope = rememberCoroutineScope()
    return remember(scope) { RecentGamesClear(scope) }
}

/** For what stands below the row. Only while it is being cleared: sorting and searching change the list at once, as ever. */
internal fun LazyItemScope.glidesUp(clear: RecentGamesClear<*>): Modifier =
    if (clear.running) Modifier.animateItem(fadeInSpec = null, placementSpec = clear.glide(), fadeOutSpec = null) else Modifier
