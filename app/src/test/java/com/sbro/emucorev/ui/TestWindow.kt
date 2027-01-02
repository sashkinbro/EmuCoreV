// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui

import android.graphics.Bitmap
import android.graphics.Canvas
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.MotionEvent
import android.view.View
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.runtime.BroadcastFrameClock
import androidx.compose.runtime.Composable
import androidx.compose.runtime.Recomposer
import androidx.compose.runtime.snapshots.Snapshot
import androidx.compose.ui.platform.compositionContext
import java.time.Duration
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.android.asCoroutineDispatcher
import kotlinx.coroutines.launch
import org.robolectric.Robolectric
import org.robolectric.Shadows.shadowOf

/**
 * A screen with animations and a finger in a test. Its frames come one by one from [settle]: those of Compose itself hang
 * on the choreographer of the first test of the process, and stand still in every class that runs later.
 */
internal class TestWindow(content: @Composable () -> Unit) {
    private val clock = BroadcastFrameClock()
    private val view: View
    private var frameTime = 0L

    init {
        val context = Handler(Looper.getMainLooper()).asCoroutineDispatcher() + clock
        val recomposer = Recomposer(context)
        CoroutineScope(context).launch { recomposer.runRecomposeAndApplyChanges() }
        val activity = Robolectric.buildActivity(ComponentActivity::class.java).setup().get()
        view = activity.window.decorView
        view.compositionContext = recomposer
        activity.setContent(content = content)
        settle(3)
    }

    /** So many frames of 60 a second. What is not drawn is not laid out either. */
    fun settle(frames: Int) = repeat(frames) {
        Snapshot.sendApplyNotifications()
        shadowOf(Looper.getMainLooper()).idleFor(Duration.ofMillis(FRAME_MS))
        frameTime += FRAME_MS * 1_000_000
        clock.sendFrame(frameTime)
        shadowOf(Looper.getMainLooper()).idle()
        view.draw(Canvas(Bitmap.createBitmap(view.width, view.height, Bitmap.Config.ARGB_8888)))
    }

    /** A finger down at ([x], [y]), [by] pixels to the side in small steps, and up. */
    fun swipe(x: Float, by: Float, y: Float = view.height / 2f, steps: Int = 12) {
        val start = SystemClock.uptimeMillis()
        fun send(action: Int, at: Float) {
            val event = MotionEvent.obtain(start, SystemClock.uptimeMillis(), action, at, y, 0)
            view.dispatchTouchEvent(event)
            event.recycle()
            settle(1)
        }
        send(MotionEvent.ACTION_DOWN, x)
        for (i in 1..steps) send(MotionEvent.ACTION_MOVE, x + by * i / steps)
        send(MotionEvent.ACTION_UP, x + by)
        settle(60)
    }

    private companion object {
        const val FRAME_MS = 16L
    }
}
