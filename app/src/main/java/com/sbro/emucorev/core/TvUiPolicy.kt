// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import com.sbro.emucorev.TvActivity
import com.sbro.emucorev.MainActivity
import android.content.ContextWrapper
import android.content.Intent
import android.app.Activity
import android.app.UiModeManager
import android.content.Context
import android.content.pm.PackageManager
import android.content.res.Configuration
import androidx.compose.runtime.staticCompositionLocalOf
import kotlin.math.roundToInt

enum class TvInterfaceMode(val preferenceValue: Int) {
    AUTO(0),
    STANDARD(1),
    TV(2);

    companion object {
        fun fromPreference(value: Int?): TvInterfaceMode {
            return entries.firstOrNull { it.preferenceValue == value } ?: AUTO
        }
    }
}

data class TvUiEnvironment(
    val launchedFromTv: Boolean = false,
    val enabled: Boolean = false
)

object TvUiPolicy {
    fun resolve(
        context: Context,
        mode: TvInterfaceMode,
        launchedFromTv: Boolean = false
    ): TvUiEnvironment {
        val systemTelevision = isSystemTelevision(context)
        return TvUiEnvironment(
            launchedFromTv = launchedFromTv,
            enabled = shouldUseTvInterface(mode, systemTelevision, launchedFromTv)
        )
    }

    fun isSystemTelevision(context: Context): Boolean {
        val hasLeanback = context.packageManager.hasSystemFeature(PackageManager.FEATURE_LEANBACK)
        val uiModeManager = context.getSystemService(UiModeManager::class.java)
        val televisionUiMode = uiModeManager?.currentModeType == Configuration.UI_MODE_TYPE_TELEVISION
        return hasLeanback || televisionUiMode
    }

    internal fun shouldUseTvInterface(
        mode: TvInterfaceMode,
        systemTelevision: Boolean,
        launchedFromTv: Boolean
    ): Boolean {
        return when (mode) {
            TvInterfaceMode.AUTO -> systemTelevision || launchedFromTv
            TvInterfaceMode.STANDARD -> false
            TvInterfaceMode.TV -> true
        }
    }
}

/** TV layout dimensions. */
object TvUiMetrics {
    /** Kept free at the sides: some TVs still cut the edges of the picture. */
    fun safeHorizontalDp(screenWidthDp: Int): Int =
        (screenWidthDp.coerceAtLeast(1) * 0.03f).roundToInt().coerceIn(16, 48)

    fun safeVerticalDp(screenHeightDp: Int): Int =
        (screenHeightDp.coerceAtLeast(1) * 0.03f).roundToInt().coerceIn(10, 27)

    /** The strip of icons beside a page. */
    @Suppress("UNUSED_PARAMETER")
    fun navigationWidthDp(screenWidthDp: Int): Int = 76

    /** The menu the strip opens into, over the page. */
    fun navigationExpandedWidthDp(screenWidthDp: Int): Int =
        (screenWidthDp.coerceAtLeast(1) * 0.32f).roundToInt().coerceIn(260, 380)

    fun contentReservedWidthDp(screenWidthDp: Int): Int =
        safeHorizontalDp(screenWidthDp) + navigationWidthDp(screenWidthDp)
}

/** The entry of a TV launcher lives on through a game: the game runs in a fresh process and comes back to it. */
object TvEntry {
    private const val EXTRA = "launched_from_tv"

    fun of(activity: Activity): Boolean =
        activity is TvActivity || activity.intent?.getBooleanExtra(EXTRA, false) == true

    fun pass(from: Context, intent: Intent): Intent {
        val activity = generateSequence(from) { (it as? ContextWrapper)?.baseContext }.firstNotNullOfOrNull { it as? Activity }
        if (activity != null && of(activity)) intent.putExtra(EXTRA, true)
        return intent
    }

    /** What the app's own library opens as, for the way back out of a game. */
    fun home(activity: Activity): Class<out Activity> = if (of(activity)) TvActivity::class.java else MainActivity::class.java
}

val LocalTvUiEnvironment = staticCompositionLocalOf { TvUiEnvironment() }
