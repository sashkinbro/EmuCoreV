// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.tv

import androidx.compose.foundation.focusGroup
import androidx.compose.foundation.layout.Box
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.compositionLocalOf
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.ui.focus.focusProperties
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusDirection
import androidx.compose.ui.input.InputMode
import androidx.compose.ui.input.InputModeManager
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.core.LocalTvUiEnvironment
import com.sbro.emucorev.core.TvUiMetrics
import com.sbro.emucorev.ui.common.GamepadUiDirection
import com.sbro.emucorev.ui.common.scrollPage
import kotlinx.coroutines.delay
import kotlin.time.Duration.Companion.milliseconds

/**
 * The frame of a page without the menu beside it. On a TV it keeps clear of the edges of the screen and gives
 * the focus to the first thing on the page; elsewhere it is not there.
 */
@Composable
fun TvPage(content: @Composable () -> Unit) {
    if (!LocalTvUiEnvironment.current.enabled) return content()
    PageFocusArea(Modifier.fillMaxSize().background(MaterialTheme.colorScheme.background).tvSafeArea()) { content() }
}

/**
 * What a page opened over [content] is laid on. While it is [covered] the remote cannot come to it, and
 * after that the focus goes back to where it was left. Only on a TV; elsewhere it is not there.
 */
@Composable
fun TvUnderPage(covered: Boolean, content: @Composable () -> Unit) {
    if (!LocalTvUiEnvironment.current.enabled) return content()
    val isCovered = rememberUpdatedState(covered)
    Box(
        Modifier
            .focusProperties { onEnter = { if (isCovered.value) cancelFocusChange() } }
            .focusGroup()
    ) {
        CompositionLocalProvider(LocalPageCovered provides covered, content = content)
    }
}

internal val LocalPageCovered = compositionLocalOf { false }

/** Keeps clear of the edges some TVs cut off; the bottom stays open, pages scroll under it. */
@Composable
internal fun Modifier.tvSafeArea(): Modifier {
    if (!LocalTvUiEnvironment.current.enabled) return this
    val configuration = LocalConfiguration.current
    val side = TvUiMetrics.safeHorizontalDp(configuration.screenWidthDp).dp
    return padding(start = side, end = side, top = TvUiMetrics.safeVerticalDp(configuration.screenHeightDp).dp)
}

/** Asks for the focus with [request] until something takes it or the user has [settled] somewhere already. */
internal suspend fun requestFirstFocus(
    inputMode: InputModeManager,
    settled: () -> Boolean,
    request: () -> Boolean
): Boolean {
    repeat(FIRST_FOCUS_TRIES) {
        withFrameNanos { }
        if (settled()) return true
        inputMode.requestInputMode(InputMode.Keyboard)
        if (runCatching(request).getOrDefault(false)) return true
        delay(FIRST_FOCUS_PAUSE)
    }
    return false
}

/**
 * Up and down of a remote scroll the page where there is nothing further to stop at: the end of a text or the
 * heading of a page could not be seen otherwise.
 */
@Composable
internal fun Modifier.remoteScroll(): Modifier {
    if (!LocalTvUiEnvironment.current.enabled) return this
    val focusManager = LocalFocusManager.current
    val view = LocalView.current
    return onKeyEvent { event ->
        val up = when (event.key) {
            Key.DirectionUp -> true
            Key.DirectionDown -> false
            else -> return@onKeyEvent false
        }
        if (event.type != KeyEventType.KeyDown) return@onKeyEvent false
        focusManager.moveFocus(if (up) FocusDirection.Up else FocusDirection.Down) ||
            view.scrollPage(if (up) GamepadUiDirection.Up else GamepadUiDirection.Down, leaves = true)
        true
    }
}

private const val FIRST_FOCUS_TRIES = 40
private val FIRST_FOCUS_PAUSE = 50.milliseconds
