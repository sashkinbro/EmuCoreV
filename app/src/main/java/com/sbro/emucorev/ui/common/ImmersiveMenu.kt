// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import android.os.Build
import android.view.View
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.platform.LocalWindowInfo
import androidx.compose.ui.window.DialogWindowProvider
import androidx.core.graphics.Insets
import androidx.core.view.ViewCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import kotlinx.coroutines.delay

/**
 * The system bars that a game or an editor has hidden, as [WindowInsetsCompat.Type]: none on an ordinary screen.
 * To be asked before a window opens over this one, and again with other [keys].
 */
@Composable
internal fun rememberHiddenBars(vararg keys: Any?): Int {
    val view = LocalView.current
    return remember(view, *keys) {
        val insets = ViewCompat.getRootWindowInsets(view) ?: return@remember 0
        val navigation = WindowInsetsCompat.Type.navigationBars()
        // The screens of the app hide the status bar alone, and stay in place when it shows.
        val noNavigation = insets.getInsetsIgnoringVisibility(navigation) == Insets.NONE
        if (insets.isVisible(navigation) && !noNavigation) return@remember 0
        listOf(WindowInsetsCompat.Type.statusBars(), navigation)
            .filterNot(insets::isVisible)
            .fold(0) { all, bar -> all or bar }
    }
}

/** Called inside a window of its own, a dialog or a menu: keeps [bars] hidden while that window has the focus. */
@Composable
internal fun KeepBarsHidden(bars: Int) {
    if (bars == 0) return
    val view = LocalView.current
    DisposableEffect(view, bars) {
        val window = generateSequence(view.parent) { it.parent }.filterIsInstance<DialogWindowProvider>().firstOrNull()?.window
        if (window != null) {
            WindowCompat.getInsetsController(window, view).apply {
                systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
                hide(bars)
            }
        } else if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            view.hideOwnBars(bars)
        }
        onDispose { }
    }
}

/** For a menu, which has no Window. */
@androidx.annotation.RequiresApi(Build.VERSION_CODES.R)
private fun View.hideOwnBars(bars: Int) {
    val controller = windowInsetsController ?: return
    controller.systemBarsBehavior = android.view.WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
    var types = 0
    if (bars and WindowInsetsCompat.Type.statusBars() != 0) types = types or android.view.WindowInsets.Type.statusBars()
    if (bars and WindowInsetsCompat.Type.navigationBars() != 0) types = types or android.view.WindowInsets.Type.navigationBars()
    controller.hide(types)
}

/**
 * What the system bars take of a game's screen, where they are hidden. Something of the system over the game may
 * bring them back for a moment, and the controls and the menu do not move for that: only bars that stay, as in
 * split screen, get their room.
 */
@Composable
internal fun steadyBarsPadding(bars: WindowInsets): PaddingValues {
    val focused = LocalWindowInfo.current.isWindowFocused
    val direction = LocalLayoutDirection.current
    val padding = bars.asPaddingValues()
    val left = padding.calculateLeftPadding(direction)
    val top = padding.calculateTopPadding()
    val right = padding.calculateRightPadding(direction)
    val bottom = padding.calculateBottomPadding()
    var steady by remember { mutableStateOf<PaddingValues>(PaddingValues.Absolute()) }
    LaunchedEffect(focused, left, top, right, bottom) {
        if (!focused) return@LaunchedEffect
        delay(BARS_STAY)
        steady = PaddingValues.Absolute(left, top, right, bottom)
    }
    return steady
}

private const val BARS_STAY = 1_000L
