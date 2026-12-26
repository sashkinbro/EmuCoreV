// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.tv

import android.os.SystemClock
import android.view.KeyEvent
import android.view.KeyboardShortcutGroup
import android.view.Menu
import android.view.SearchEvent
import android.view.View
import android.view.Window
import androidx.activity.compose.LocalActivity
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.ExperimentalComposeUiApi
import androidx.compose.ui.Modifier
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.platform.InterceptPlatformTextInput
import androidx.compose.ui.platform.PlatformTextInputInterceptor
import androidx.compose.ui.window.DialogWindowProvider
import com.sbro.emucorev.core.LocalTvUiEnvironment
import kotlinx.coroutines.CompletableDeferred

/**
 * On a TV the focus walks through text fields like through any other control, and the keyboard would cover
 * half the screen each time. Here it waits for OK on the field, unless OK has just opened the field: a search button
 * is pressed to type. Elsewhere text fields work as always.
 */
@OptIn(ExperimentalComposeUiApi::class)
@Composable
internal fun TvTyping(content: @Composable () -> Unit) {
    val enabled by rememberUpdatedState(LocalTvUiEnvironment.current.enabled)
    val activityWindow by rememberUpdatedState(LocalActivity.current?.window)
    val lastOk = remember { LastOk() }
    val interceptor = remember {
        PlatformTextInputInterceptor { request, next ->
            if (enabled && !lastOk.justPressed()) (next.view.dialogWindow() ?: activityWindow)?.let { awaitOk(it) }
            next.startInputMethod(request)
        }
    }
    InterceptPlatformTextInput(interceptor) {
        if (!enabled) return@InterceptPlatformTextInput content()
        Box(
            Modifier.fillMaxSize().onPreviewKeyEvent {
                if (it.nativeKeyEvent.keyCode in OK_KEYS) lastOk.time = SystemClock.uptimeMillis()
                false
            },
            propagateMinConstraints = true
        ) {
            CompositionLocalProvider(LocalLastOk provides lastOk, content = content)
        }
    }
}

/** When OK was last pressed in the activity's window. */
internal class LastOk {
    var time = 0L

    fun justPressed() = SystemClock.uptimeMillis() - time < 700
}

internal val LocalLastOk = staticCompositionLocalOf<LastOk?> { null }

private fun View.dialogWindow(): Window? =
    generateSequence(this as Any?) { (it as? View)?.parent }.filterIsInstance<DialogWindowProvider>().firstOrNull()?.window

/** Returns when OK is pressed in [window]; that press goes no further. */
private suspend fun awaitOk(window: Window) {
    val before = window.callback ?: return
    val pressed = CompletableDeferred<Unit>()
    val watching = object : WindowCallback(before) {
        override fun dispatchKeyEvent(event: KeyEvent): Boolean {
            if (event.keyCode !in OK_KEYS) return super.dispatchKeyEvent(event)
            // On release: a keyboard opened on the press would take the release for its first key.
            if (event.action == KeyEvent.ACTION_UP) pressed.complete(Unit)
            return true
        }
    }
    window.callback = watching
    try {
        pressed.await()
    } finally {
        if (window.callback === watching) window.callback = before
    }
}

internal val OK_KEYS = setOf(
    KeyEvent.KEYCODE_DPAD_CENTER,
    KeyEvent.KEYCODE_ENTER,
    KeyEvent.KEYCODE_NUMPAD_ENTER,
    KeyEvent.KEYCODE_BUTTON_A,
    KeyEvent.KEYCODE_BUTTON_1
)

/** Passes everything on; the interface's own default methods would not be passed on by Kotlin's `by`. */
private open class WindowCallback(private val next: Window.Callback) : Window.Callback by next {
    override fun onSearchRequested(searchEvent: SearchEvent?): Boolean = next.onSearchRequested(searchEvent)

    override fun onProvideKeyboardShortcuts(data: MutableList<KeyboardShortcutGroup>?, menu: Menu?, deviceId: Int) =
        next.onProvideKeyboardShortcuts(data, menu, deviceId)

    override fun onPointerCaptureChanged(hasCapture: Boolean) = next.onPointerCaptureChanged(hasCapture)
}
