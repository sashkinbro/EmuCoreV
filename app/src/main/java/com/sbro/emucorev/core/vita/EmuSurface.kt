// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.vita

import android.content.Context
import android.os.Build
import android.util.Log
import android.view.GestureDetector
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.Surface
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.View

/**
 * The game surface: hands the Android surface to the core, and turns touches, gamepad motion and keys into core input.
 */
class EmuSurface(context: Context) : SurfaceView(context),
    SurfaceHolder.Callback,
    View.OnKeyListener,
    View.OnTouchListener,
    View.OnGenericMotionListener {
    private val emulator = context as? Emulator

    private var surfaceWidth = 1.0f
    private var surfaceHeight = 1.0f

    /** The surface exists and has a size: the emulation thread may start. */
    @JvmField
    var mIsSurfaceReady = false

    private val doubleTapDetector = GestureDetector(
        context,
        object : GestureDetector.SimpleOnGestureListener() {
            override fun onDoubleTap(e: MotionEvent): Boolean {
                emulator?.requestOverlayMenuButtonReveal()
                return false
            }
        }
    ).apply { setIsLongpressEnabled(false) }

    init {
        holder.addCallback(this)
        // The picture must not get Android's light overlay while it has the focus.
        defaultFocusHighlightEnabled = false
        isFocusable = true
        isFocusableInTouchMode = true
        requestFocus()
        setOnKeyListener(this)
        setOnTouchListener(this)
        setOnGenericMotionListener(this)
    }

    fun handleResume() {
        isFocusable = true
        isFocusableInTouchMode = true
        requestFocus()
        setOnKeyListener(this)
        setOnTouchListener(this)
    }

    /**
     * The lifecycle state and the core's window are process-wide. When a game is closed and the next one started in the
     * same process, the finished activity's surface can report surfaceDestroyed after the new activity's onCreate: that
     * callback must not pause the new session (B151).
     */
    private val isCurrentSurface: Boolean get() = HostActivity.mSurface === this

    override fun surfaceCreated(holder: SurfaceHolder) {
        // Counted by the core: a destroyed surface of the previous activity must not hide this one from it.
        HostBridge.surfaceCreated(holder.surface)
        declareGuestFrameRate()
    }

    /**
     * Tells the system the content is 60 fps fixed-rate, so it picks a panel mode that is a multiple of 60
     * (60/120) where one exists. Only a hint: on other panels the native vsync follower paces the guest.
     * With frame generation it may be twice as much.
     */
    fun declareGuestFrameRate() {
        val rate = if (emulator?.framesMadeBetween == true && display?.supportedModes.orEmpty().any { it.refreshRate >= 119.5f }) 120f else 60f
        if (emulator?.isGameSession != true || !holder.surface.isValid) return
        try {
            when {
                Build.VERSION.SDK_INT >= Build.VERSION_CODES.S -> holder.surface.setFrameRate(
                    rate, Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE, Surface.CHANGE_FRAME_RATE_ONLY_IF_SEAMLESS
                )
                Build.VERSION.SDK_INT >= Build.VERSION_CODES.R -> holder.surface.setFrameRate(
                    rate, Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE
                )
            }
        } catch (_: RuntimeException) {
            // frame-rate hints are optional
        }
    }

    override fun surfaceDestroyed(holder: SurfaceHolder) {
        mIsSurfaceReady = false
        HostBridge.surfaceDestroyed()
        if (!isCurrentSurface) {
            Log.v(TAG, "surfaceDestroyed() of a previous session's surface ignored")
            return
        }
        HostActivity.mNextNativeState = HostActivity.NativeState.PAUSED
        HostActivity.handleNativeState()
    }

    @Suppress("PLATFORM_CLASS_MAPPED_TO_KOTLIN") // wait/notify need java.lang.Object
    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
        if (HostActivity.mSingleton == null || HostActivity.mHasNativeShutdown || !isCurrentSurface) {
            return
        }

        surfaceWidth = width.toFloat()
        surfaceHeight = height.toFloat()

        // HostActivity.sendCommand waits for the layout to follow a window style change.
        val context = HostActivity.getContext()
        synchronized(context) {
            (context as java.lang.Object).notifyAll()
        }

        Log.v(TAG, "Window size: ${width}x$height")
        HostBridge.surfaceChanged(width, height)

        mIsSurfaceReady = true
        HostActivity.mNextNativeState = HostActivity.NativeState.RESUMED
        HostActivity.handleNativeState()
    }

    override fun onKey(v: View, keyCode: Int, event: KeyEvent): Boolean {
        if (HostActivity.mHasNativeShutdown) {
            return false
        }
        return HostActivity.handleKeyEvent(keyCode, event, null)
    }

    private fun normalizedX(x: Float): Float = if (surfaceWidth <= 1f) 0.5f else x / (surfaceWidth - 1f)

    private fun normalizedY(y: Float): Float = if (surfaceHeight <= 1f) 0.5f else y / (surfaceHeight - 1f)

    override fun onTouch(v: View, event: MotionEvent): Boolean {
        doubleTapDetector.onTouchEvent(event)
        if (HostActivity.mHasNativeShutdown) {
            return false
        }
        val touchDeviceId = event.deviceId
        val pointerCount = event.pointerCount
        val action = event.actionMasked
        var index = 0

        if (action == MotionEvent.ACTION_POINTER_UP || action == MotionEvent.ACTION_POINTER_DOWN) {
            index = event.actionIndex
        }

        do {
            val toolType = event.getToolType(index)
            // Mouse and pen pointers are not fingers: the keyboard/mouse path and the overlay own them.
            if (toolType != MotionEvent.TOOL_TYPE_MOUSE && toolType != MotionEvent.TOOL_TYPE_STYLUS &&
                toolType != MotionEvent.TOOL_TYPE_ERASER
            ) {
                val type = when (action) {
                    MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> HostBridge.FINGER_DOWN
                    MotionEvent.ACTION_MOVE -> HostBridge.FINGER_MOTION
                    MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> HostBridge.FINGER_UP
                    MotionEvent.ACTION_CANCEL -> HostBridge.FINGER_CANCELED
                    else -> 0
                }
                if (type != 0) {
                    HostBridge.finger(
                        type,
                        touchDeviceId.toLong(),
                        event.getPointerId(index).toLong(),
                        normalizedX(event.getX(index)),
                        normalizedY(event.getY(index)),
                        event.getPressure(index).coerceAtMost(1.0f),
                    )
                }
            }

            if (action == MotionEvent.ACTION_POINTER_UP || action == MotionEvent.ACTION_POINTER_DOWN) {
                break
            }
        } while (++index < pointerCount)

        return true
    }

    override fun onGenericMotion(v: View, event: MotionEvent): Boolean {
        if ((event.source and InputDevice.SOURCE_CLASS_JOYSTICK) == InputDevice.SOURCE_CLASS_JOYSTICK &&
            HostGamepads.isGamepadSource(event.deviceId)
        ) {
            return HostGamepads.onMotion(event)
        }
        return false
    }

    private companion object {
        const val TAG = "EmuSurface"
    }
}
