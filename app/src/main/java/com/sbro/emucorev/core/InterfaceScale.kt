// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import android.app.Activity
import android.content.Context
import android.content.res.Configuration
import androidx.compose.foundation.relocation.BringIntoViewRequester
import androidx.compose.foundation.relocation.bringIntoViewRequester
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.data.CustomizationPreferences
import kotlin.math.roundToInt

/**
 * The size of the whole interface. The activity's own resources get another density, as if the display size were
 * changed in the Android settings but for this app only, so every screen, dialog, menu and native view follows.
 * At 100% the resources stay the way Android made them.
 */
object InterfaceScale {
    const val NORMAL = 1f

    /** The scale the interface is drawn with now. */
    var current by mutableFloatStateOf(NORMAL)
        private set

    /** For attachBaseContext: the first frame has its final size already. */
    fun wrap(base: Context): Context {
        val scale = stored(base)
        current = scale
        if (scale == NORMAL) return base
        val clean = Configuration(base.resources.configuration)
        // Resources of its own: the other activities and the application may share the ones of [base].
        val own = base.createConfigurationContext(Configuration().apply { densityDpi = scaled(clean.densityDpi, scale) })
        update(own, clean, scale)
        return own
    }

    /** Gives the running [activity] another [scale]; [clean] is what Android says about its window. */
    fun apply(activity: Activity, clean: Configuration, scale: Float) {
        current = scale
        // Never scaled, so there is nothing to take back either.
        if (scale == NORMAL && activity.resources.configuration.densityDpi == clean.densityDpi) return
        update(activity, clean, scale)
        // What is on the screen measures itself again.
        activity.window.decorView.dispatchConfigurationChanged(activity.resources.configuration)
    }

    /** For an activity that has not seen the setting change, like a game left in the background. */
    fun refresh(activity: Activity, clean: Configuration) {
        val scale = stored(activity)
        if (scale != current || activity.resources.configuration.densityDpi != scaled(clean.densityDpi, scale)) apply(activity, clean, scale)
    }

    private fun stored(context: Context) = CustomizationPreferences(context).use { it.current.interfaceScalePercent / 100f }

    private fun update(context: Context, clean: Configuration, scale: Float) {
        val resources = context.resources
        // The language of the app stays.
        val configuration = Configuration(resources.configuration).apply {
            orientation = clean.orientation
            densityDpi = scaled(clean.densityDpi, scale)
            screenWidthDp = (clean.screenWidthDp / scale).roundToInt()
            screenHeightDp = (clean.screenHeightDp / scale).roundToInt()
            smallestScreenWidthDp = (clean.smallestScreenWidthDp / scale).roundToInt()
        }
        @Suppress("DEPRECATION") // The way that needs no restart of the activity, and so of a running game.
        resources.updateConfiguration(configuration, resources.displayMetrics)
    }

    private fun scaled(densityDpi: Int, scale: Float) = (densityDpi * scale).roundToInt()
}

/** The density for what has a size setting of its own, like the touch controls: [InterfaceScale] does not change it. */
@Composable
internal fun ownSizeDensity(): Density {
    val density = LocalDensity.current
    return Density(density.density / InterfaceScale.current, density.fontScale)
}

/** A distance measured in the interface, for something drawn with [ownSizeDensity]. */
internal fun Dp.inOwnSize(): Dp = this * InterfaceScale.current

/** Another scale moves everything on a page; the control that has changed it stays in sight. */
@Composable
internal fun Modifier.staysWhenScaled(): Modifier {
    val view = remember { BringIntoViewRequester() }
    val scale = InterfaceScale.current
    val margin = with(LocalDensity.current) { 160.dp.toPx() }
    var height by remember { mutableIntStateOf(0) }
    val before = remember { floatArrayOf(scale) }
    LaunchedEffect(scale) {
        if (before[0] == scale) return@LaunchedEffect
        before[0] = scale
        // The page has to be laid out in the new size first.
        repeat(3) { withFrameNanos { } }
        view.bringIntoView(Rect(0f, -margin, 1f, height + margin))
    }
    return bringIntoViewRequester(view).onSizeChanged { height = it.height }
}
