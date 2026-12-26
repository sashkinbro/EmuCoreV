// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import com.sbro.emucorev.tv.LocalPageFocused
import androidx.activity.compose.BackHandler
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.runtime.withFrameNanos
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.runtime.getValue
import android.graphics.Rect
import android.os.SystemClock
import android.view.InputDevice
import android.view.MotionEvent
import android.view.View
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import com.sbro.emucorev.core.LocalTvUiEnvironment

enum class GamepadUiDirection {
    Up,
    Down,
    Left,
    Right
}

/**
 * With nothing further to stop at, up and down scroll the page, or what lies past its last button
 * could not be seen. Done as a mouse wheel would, in the middle of the screen. If it [leaves], the mouse
 * goes away again, and what was under it does not stay lit.
 */
internal fun View.scrollPage(direction: GamepadUiDirection, leaves: Boolean): Boolean {
    val ticks = when (direction) {
        GamepadUiDirection.Up -> SCROLL_TICKS
        GamepadUiDirection.Down -> -SCROLL_TICKS
        else -> return false
    }
    val now = SystemClock.uptimeMillis()
    val pointer = MotionEvent.PointerProperties().apply { toolType = MotionEvent.TOOL_TYPE_MOUSE }
    val place = MotionEvent.PointerCoords().apply {
        x = if (leaves) focusedX() ?: (width * 0.6f) else width * 0.6f
        y = height * 0.5f
        setAxisValue(MotionEvent.AXIS_VSCROLL, ticks)
    }
    fun send(action: Int): Boolean {
        val event = MotionEvent.obtain(
            now, now, action, 1, arrayOf(pointer), arrayOf(place),
            0, 0, 1f, 1f, 0, 0, InputDevice.SOURCE_MOUSE, 0
        )
        return dispatchGenericMotionEvent(event).also { event.recycle() }
    }
    val scrolled = send(MotionEvent.ACTION_SCROLL)
    if (leaves) send(MotionEvent.ACTION_HOVER_EXIT)
    return scrolled
}

/** The middle of the control in focus: a narrow panel at the side is scrolled, not what is beside it. */
private fun View.focusedX(): Float? {
    val control = Rect()
    getFocusedRect(control)
    return control.exactCenterX().takeIf { !control.isEmpty }
}

/** On TV a field that has just been opened takes the focus by itself. */
@Composable
internal fun Modifier.tvFocusOnShow(): Modifier {
    if (!LocalTvUiEnvironment.current.enabled) return this
    val focus = remember { FocusRequester() }
    LaunchedEffect(Unit) { focus.requestFocus() }
    return focusRequester(focus)
}

private const val SCROLL_TICKS = 3f

/** On a TV the focus in a row of tabs goes along when the shoulder buttons of a gamepad change the tab. */
@Composable
internal fun Modifier.followSelected(selected: Any?, selectedFocusRequester: FocusRequester?): Modifier {
    if (!LocalTvUiEnvironment.current.enabled || selectedFocusRequester == null) return this
    var inside by remember { mutableStateOf(false) }
    LaunchedEffect(selected) {
        // The row may still be scrolling the tab into view.
        repeat(20) {
            if (!inside) return@LaunchedEffect
            withFrameNanos { }
            if (runCatching { selectedFocusRequester.requestFocus() }.getOrDefault(false)) return@LaunchedEffect
        }
    }
    return onFocusChanged { inside = it.hasFocus }
}

/** On a TV, Back climbs from deep in a tab to the row of [tabs] first. */
@Composable
internal fun Modifier.tvBackToTabs(tabs: FocusRequester): Modifier {
    var inTabs by remember { mutableStateOf(false) }
    BackHandler(enabled = LocalPageFocused.current && !inTabs) { tabs.requestFocus() }
    return onFocusChanged { inTabs = it.hasFocus }
}
