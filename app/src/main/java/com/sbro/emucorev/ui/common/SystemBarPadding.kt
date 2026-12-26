// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import android.os.Build
import android.view.RoundedCorner
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.calculateEndPadding
import androidx.compose.foundation.layout.calculateStartPadding
import androidx.compose.foundation.layout.displayCutout
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.statusBarsIgnoringVisibility
import androidx.compose.runtime.Composable
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.unit.Dp

internal fun roundedCornerVerticalInsets(insets: android.view.WindowInsets?): WindowInsets {
    if (Build.VERSION.SDK_INT < Build.VERSION_CODES.S || insets == null) return WindowInsets(0, 0, 0, 0)

    // A full-width focus outline fits below the upper arcs and above the lower arcs.
    fun radius(position: Int) = insets.getRoundedCorner(position)?.radius ?: 0
    return WindowInsets(
        top = maxOf(radius(RoundedCorner.POSITION_TOP_LEFT), radius(RoundedCorner.POSITION_TOP_RIGHT)),
        bottom = maxOf(radius(RoundedCorner.POSITION_BOTTOM_LEFT), radius(RoundedCorner.POSITION_BOTTOM_RIGHT))
    )
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun appStatusBarTopPadding(): Dp {
    val statusBarTop = WindowInsets.statusBarsIgnoringVisibility
        .asPaddingValues()
        .calculateTopPadding()
    val cutoutTop = WindowInsets.displayCutout
        .asPaddingValues()
        .calculateTopPadding()
    return maxOf(statusBarTop, cutoutTop)
}

@Composable
fun appScreenTopPadding(): Dp = appStatusBarTopPadding()

@Composable
fun navigationBarsHorizontalPaddingValues(): PaddingValues {
    val layoutDirection = LocalLayoutDirection.current
    val navigationBarsPadding = WindowInsets.navigationBars.asPaddingValues()
    return PaddingValues(
        start = navigationBarsPadding.calculateStartPadding(layoutDirection),
        end = navigationBarsPadding.calculateEndPadding(layoutDirection)
    )
}
