// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

package com.sbro.emucorev.ui.emulation

import android.view.MotionEvent
import androidx.compose.runtime.staticCompositionLocalOf
import com.sbro.emucorev.core.vita.HostBridge

/**
 * Fingers that press on-screen buttons, handed to the touch screen of the game as well: what a game draws under the buttons
 * can be pressed without moving them away. The sticks are left out, a thumb resting on one would drag over the screen.
 */
internal class TouchThrough(private val send: (type: Int, finger: Long, x: Float, y: Float) -> Unit) {
    private class Finger(val since: Long, var x: Float, var y: Float)

    private val fingers = HashMap<Int, Finger>()

    /** x, y: 0..1 of the surface of the game; since: when the finger came down. Two controls may report the same finger. */
    fun down(finger: Int, since: Long, x: Float, y: Float) {
        if (!x.isFinite() || !y.isFinite() || x !in 0f..1f || y !in 0f..1f) return
        if (fingers[finger]?.since == since) return
        up(finger)
        fingers[finger] = Finger(since, x, y)
        send(HostBridge.FINGER_DOWN, FIRST_FINGER + finger, x, y)
    }

    fun move(finger: Int, x: Float, y: Float) {
        val known = fingers[finger] ?: return
        if (!x.isFinite() || !y.isFinite()) return
        val toX = x.coerceIn(0f, 1f)
        val toY = y.coerceIn(0f, 1f)
        if (toX == known.x && toY == known.y) return
        known.x = toX
        known.y = toY
        send(HostBridge.FINGER_MOTION, FIRST_FINGER + finger, toX, toY)
    }

    fun up(finger: Int) {
        val known = fingers.remove(finger) ?: return
        send(HostBridge.FINGER_UP, FIRST_FINGER + finger, known.x, known.y)
    }

    /** The buttons went away under the fingers (menu, editor, another layout): nothing may stay pressed in the game. */
    fun releaseAll() = fingers.keys.toList().forEach(::up)

    /** An event of a control at left, top (pixels of a canvas of the given size); its coordinates start at the control. */
    fun onEvent(event: MotionEvent, left: Float, top: Float, width: Float, height: Float, controlWidth: Float, controlHeight: Float) {
        if (width <= 0f || height <= 0f) return
        fun at(index: Int) = (left + event.getX(index)) / width to (top + event.getY(index)) / height
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                val index = event.actionIndex
                // the event carries every finger on the screen, also those of other controls
                if (event.getX(index) in 0f..controlWidth && event.getY(index) in 0f..controlHeight) {
                    val (x, y) = at(index)
                    down(event.getPointerId(index), event.eventTime, x, y)
                }
            }
            MotionEvent.ACTION_MOVE -> for (index in 0 until event.pointerCount) {
                val (x, y) = at(index)
                move(event.getPointerId(index), x, y)
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> up(event.getPointerId(event.actionIndex))
            MotionEvent.ACTION_CANCEL -> releaseAll()
        }
    }

    private companion object {
        /** Away from the pointer ids of Android, which the surface itself uses. */
        const val FIRST_FINGER = 1000L
    }
}

/** null: touches on the buttons stay with the buttons. */
internal val LocalTouchThrough = staticCompositionLocalOf<TouchThrough?> { null }
