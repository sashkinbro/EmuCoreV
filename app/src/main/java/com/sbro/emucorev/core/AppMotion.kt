// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import android.app.Activity
import android.content.Context
import android.database.ContentObserver
import android.os.Handler
import android.os.Looper
import android.provider.Settings
import androidx.compose.animation.core.FiniteAnimationSpec
import androidx.compose.animation.core.Spring
import androidx.compose.animation.core.SpringSpec
import androidx.compose.animation.core.VisibilityThreshold
import androidx.compose.animation.core.snap
import androidx.compose.animation.core.spring
import androidx.compose.foundation.gestures.TargetedFlingBehavior
import androidx.compose.foundation.pager.PagerDefaults
import androidx.compose.foundation.pager.PagerState
import androidx.compose.material3.MotionScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.InternalComposeUiApi
import androidx.compose.ui.MotionDurationScale
import androidx.compose.ui.platform.WindowRecomposerFactory
import androidx.compose.ui.platform.WindowRecomposerPolicy
import androidx.compose.ui.platform.createLifecycleAwareWindowRecomposer
import com.sbro.emucorev.R
import kotlin.math.roundToInt
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.collectLatest

/** What the animations of the app are divided into; everything outside these follows [AnimationSpeeds.all] alone. */
enum class MotionKind { SCREENS, PAGES, WINDOWS, GAME_MENU, DECORATIONS }

/** How long animations last against their usual time: 0 switches them off, 2 makes them twice as long. */
data class AnimationSpeeds(
    val all: Float = NORMAL,
    val screens: Float = NORMAL,
    val pages: Float = NORMAL,
    val windows: Float = NORMAL,
    val gameMenu: Float = NORMAL,
    val decorations: Float = NORMAL
) {
    fun of(kind: MotionKind): Float = when (kind) {
        MotionKind.SCREENS -> screens
        MotionKind.PAGES -> pages
        MotionKind.WINDOWS -> windows
        MotionKind.GAME_MENU -> gameMenu
        MotionKind.DECORATIONS -> decorations
    }

    fun with(kind: MotionKind, value: Float): AnimationSpeeds = when (kind) {
        MotionKind.SCREENS -> copy(screens = value)
        MotionKind.PAGES -> copy(pages = value)
        MotionKind.WINDOWS -> copy(windows = value)
        MotionKind.GAME_MENU -> copy(gameMenu = value)
        MotionKind.DECORATIONS -> copy(decorations = value)
    }

    fun encode(): String = listOf(all, screens, pages, windows, gameMenu, decorations).joinToString(";")

    companion object {
        const val NORMAL = 1f
        const val MAX = 3f

        /** The ready-made speeds, from none to the slowest. */
        val PRESETS = listOf(0f, 0.5f, 0.75f, NORMAL, 1.5f, 2f)

        fun decode(text: String?): AnimationSpeeds {
            val values = text?.split(';')?.map { part ->
                part.toFloatOrNull()?.takeIf(Float::isFinite)?.let { (it.coerceIn(0f, MAX) * 4).roundToInt() / 4f } ?: NORMAL
            }.orEmpty()
            fun at(index: Int) = values.getOrElse(index) { NORMAL }
            return AnimationSpeeds(at(0), at(1), at(2), at(3), at(4), at(5))
        }
    }
}

/**
 * The speed of every animation in the app. Compose asks it for the time scale of each window, so an ordinary
 * animation needs nothing of its own.
 *
 * Inside Compose animations only the part of a [MotionKind] is to be added: [millis], [loopMillis]. What Compose does
 * not scale (delays, a page let go by a finger, clocks of drawings) takes the whole: [total], [motionDelay].
 */
object AppMotion : MotionDurationScale {
    /** The scale from the Android settings; 0 there switches off the animations here as well. */
    private var system by mutableFloatStateOf(1f)

    var speeds by mutableStateOf(AnimationSpeeds())
        private set

    override val scaleFactor: Float get() = system * speeds.all

    /** No animations at all, by either of the two settings. */
    val off: Boolean get() = scaleFactor == 0f

    fun total(kind: MotionKind): Float = scaleFactor * speeds.of(kind)

    /** For the specs of Compose animations. */
    fun millis(kind: MotionKind, usual: Int): Int = (usual * speeds.of(kind)).roundToInt()

    /** The same for an endless animation, which cannot have a length of 0: switched off, it practically stands still. */
    fun loopMillis(usual: Int): Int =
        if (speeds.decorations == 0f) STANDS_STILL else millis(MotionKind.DECORATIONS, usual).coerceAtLeast(1)

    fun apply(speeds: AnimationSpeeds) {
        this.speeds = speeds
    }

    /** Before the first window of the process: every window made after this one runs at the speed set here. */
    @OptIn(InternalComposeUiApi::class)
    fun install(context: Context, speeds: AnimationSpeeds) {
        apply(speeds)
        val resolver = context.applicationContext.contentResolver
        fun readSystem() {
            system = runCatching { Settings.Global.getFloat(resolver, Settings.Global.ANIMATOR_DURATION_SCALE, 1f) }
                .getOrDefault(1f).coerceAtLeast(0f)
        }
        readSystem()
        val _ = runCatching {
            resolver.registerContentObserver(
                Settings.Global.getUriFor(Settings.Global.ANIMATOR_DURATION_SCALE), false,
                object : ContentObserver(Handler(Looper.getMainLooper())) {
                    override fun onChange(selfChange: Boolean) = readSystem()
                }
            )
        }
        WindowRecomposerPolicy.setFactory(
            WindowRecomposerFactory { view -> view.createLifecycleAwareWindowRecomposer(AppMotion) }
        )
    }

    /** Dialogs are opened and closed by Android itself, which knows only animations from the resources. */
    fun applyToDialogs(activity: Activity) {
        val scale = speeds.all * speeds.windows
        activity.theme.applyStyle(
            when {
                scale == 0f -> R.style.DialogMotion_Off
                scale < 0.9f -> R.style.DialogMotion_Fast
                scale > 1.25f -> R.style.DialogMotion_Slow
                else -> R.style.DialogMotion_Normal
            },
            true
        )
    }

    private const val STANDS_STILL = 100_000_000
}

/** Waits for as long as an animation of [usual] milliseconds takes now. */
suspend fun motionDelay(kind: MotionKind, usual: Long) = delay((usual * AppMotion.total(kind)).toLong())

/** A spring of the present speed: its time grows as the root of the softness. */
fun <T> motionSpring(kind: MotionKind, dampingRatio: Float, stiffness: Float): FiniteAnimationSpec<T> {
    val scale = AppMotion.speeds.of(kind)
    return if (scale == 0f) snap() else spring(dampingRatio, stiffness / (scale * scale))
}

/** How a page settles once the finger is gone; Compose leaves this movement at its usual speed. */
@Composable
fun motionPageFling(state: PagerState): TargetedFlingBehavior {
    val scale = AppMotion.total(MotionKind.PAGES)
    val settle = remember(scale) {
        if (scale == 0f) snap()
        else spring(
            stiffness = Spring.StiffnessMediumLow / (scale * scale),
            visibilityThreshold = Int.VisibilityThreshold.toFloat()
        )
    }
    return PagerDefaults.flingBehavior(state, snapAnimationSpec = settle)
}

/**
 * The clock of something that moves by itself: [tick] gets the time of the frame and the seconds that have passed for
 * the drawing. Another speed changes the pace from there on, without a jump; switched off, the picture stands still.
 */
suspend fun runDecorationClock(tick: (frameNanos: Long, seconds: Float) -> Unit) {
    var seconds = 0.0
    snapshotFlow { AppMotion.total(MotionKind.DECORATIONS) }.collectLatest { scale ->
        if (scale <= 0f) return@collectLatest
        var last = withFrameNanos { it }
        while (true) withFrameNanos { now ->
            seconds += (now - last) / 1_000_000_000.0 / scale
            last = now
            tick(now, seconds.toFloat())
        }
    }
}

/** Material's own movements (menus, sheets, the drawer, switches) at the speed of [MotionKind.WINDOWS]. */
@Composable
fun rememberMotionScheme(): MotionScheme {
    val scale = AppMotion.speeds.windows
    return remember(scale) {
        val standard = MotionScheme.standard()
        if (scale == AnimationSpeeds.NORMAL) standard else ScaledMotionScheme(standard, scale)
    }
}

private class ScaledMotionScheme(private val base: MotionScheme, private val scale: Float) : MotionScheme {
    override fun <T> defaultSpatialSpec(): FiniteAnimationSpec<T> = base.defaultSpatialSpec<T>().scaled()
    override fun <T> fastSpatialSpec(): FiniteAnimationSpec<T> = base.fastSpatialSpec<T>().scaled()
    override fun <T> slowSpatialSpec(): FiniteAnimationSpec<T> = base.slowSpatialSpec<T>().scaled()
    override fun <T> defaultEffectsSpec(): FiniteAnimationSpec<T> = base.defaultEffectsSpec<T>().scaled()
    override fun <T> fastEffectsSpec(): FiniteAnimationSpec<T> = base.fastEffectsSpec<T>().scaled()
    override fun <T> slowEffectsSpec(): FiniteAnimationSpec<T> = base.slowEffectsSpec<T>().scaled()

    private fun <T> FiniteAnimationSpec<T>.scaled(): FiniteAnimationSpec<T> = when {
        scale == 0f -> snap()
        this is SpringSpec<T> -> SpringSpec(dampingRatio, stiffness / (scale * scale), visibilityThreshold)
        else -> this
    }
}
