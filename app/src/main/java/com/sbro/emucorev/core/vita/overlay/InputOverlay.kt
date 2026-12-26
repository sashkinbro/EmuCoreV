// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.vita.overlay

import android.content.Context
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import com.sbro.emucorev.core.InputRemapper
import com.sbro.emucorev.core.VitaCoreConfig
import com.sbro.emucorev.data.PadKeys
import com.sbro.emucorev.core.VitaGameSettingsRepository
import com.sbro.emucorev.core.vita.Emulator

class InputOverlay(context: Context) {
    private val emulator = context as? Emulator
    private val repository = VitaGameSettingsRepository(context)
    private var latestConfig: VitaCoreConfig = repository.loadProfile(emulator?.currentGameIdOrIntent().orEmpty()).config
    private val controllerAttachment = ControllerAttachmentState()
    private var touchControlsRuntimeActive by mutableStateOf(true)

    var hasReceivedCoreState by mutableStateOf(false)
        private set

    var coreOverlayMask by mutableIntStateOf(0)
        private set

    var overlayEditMode by mutableStateOf(false)
        private set

    var overlayScale by mutableFloatStateOf(latestConfig.overlayScale)
        private set

    var overlayOpacity by mutableIntStateOf(latestConfig.overlayOpacity.coerceIn(10, 100))
        private set

    val effectiveOverlayMask: Int
        get() {
            if (!touchControlsRuntimeActive) {
                return 0
            }
            if (!latestConfig.enableGamepadOverlay) {
                return 0
            }
            if (!hasReceivedCoreState) {
                return buildDisplayMask(latestConfig)
            }
            if (coreOverlayMask == 0) {
                return buildDisplayMask(latestConfig)
            }
            return buildDisplayMask(latestConfig)
        }

    fun synchronizeConfig(config: VitaCoreConfig) {
        latestConfig = config
        overlayScale = config.overlayScale
        overlayOpacity = config.overlayOpacity.coerceIn(10, 100)
        syncControllerAttachment()
    }

    fun setState(overlayMask: Int) {
        hasReceivedCoreState = true
        coreOverlayMask = overlayMask
        syncControllerAttachment()
    }

    fun ensureControllerAttached(): Boolean {
        syncControllerAttachment()
        return controllerAttachment.isAttached
    }

    /** Input wrappers used by the on-screen controls so a dropped native controller self-heals. */
    private val mainHandler = android.os.Handler(android.os.Looper.getMainLooper())
    private val buttonHoldGuard = ButtonHoldGuard(
        clock = android.os.SystemClock::uptimeMillis,
        schedule = { delayMs, action -> mainHandler.postDelayed(action, delayMs) },
        apply = { button, pressed -> if (ensureControllerAttached()) setButton(button, pressed) }
    )

    // What the overlay (and the gyro) hold, before the button remap; see InputRemapper.
    private val remapLock = Any()
    private var rawPad = InputRemapper.PadState.NEUTRAL
    private var emittedPad = InputRemapper.PadState.NEUTRAL

    fun sendButton(button: Int, pressed: Boolean) {
        val key = when (button) {
            ControlId.l2 -> PadKeys.L2
            ControlId.r2 -> PadKeys.R2
            else -> button.takeIf { it in PadKeys.DIGITAL }
        }
        if (key == null) {
            buttonHoldGuard.send(button, pressed)
            return
        }
        submitRaw { raw ->
            when (key) {
                PadKeys.L2 -> raw.copy(l2 = if (pressed) 1f else 0f)
                PadKeys.R2 -> raw.copy(r2 = if (pressed) 1f else 0f)
                else -> raw.copy(buttons = if (pressed) raw.buttons + key else raw.buttons - key)
            }
        }
    }

    fun sendAxis(axis: Int, value: Short) {
        val amount = (value / 32767f).coerceIn(-1f, 1f)
        submitRaw { raw ->
            when (axis) {
                ControlId.axis_left_x -> raw.copy(leftX = amount)
                ControlId.axis_left_y -> raw.copy(leftY = amount)
                ControlId.axis_right_x -> raw.copy(rightX = amount)
                ControlId.axis_right_y -> raw.copy(rightY = amount)
                else -> raw
            }
        }
    }

    private fun submitRaw(transform: (InputRemapper.PadState) -> InputRemapper.PadState) {
        synchronized(remapLock) {
            rawPad = transform(rawPad)
            emitMappedLocked()
        }
    }

    /** Sends the remapped overlay state again (turbo phase or a changed profile). */
    private fun refreshMapped() {
        synchronized(remapLock) { emitMappedLocked() }
    }

    private fun emitMappedLocked() {
        val next = InputRemapper.map(InputRemapper.CHANNEL_TOUCH, rawPad, ::refreshMapped)
        val previous = emittedPad
        emittedPad = next
        (previous.buttons - next.buttons).forEach { buttonHoldGuard.send(it, false) }
        (next.buttons - previous.buttons).forEach { buttonHoldGuard.send(it, true) }
        val l2 = next.l2 >= 0.5f
        if (l2 != previous.l2 >= 0.5f) buttonHoldGuard.send(ControlId.l2, l2)
        val r2 = next.r2 >= 0.5f
        if (r2 != previous.r2 >= 0.5f) buttonHoldGuard.send(ControlId.r2, r2)
        fun axis(id: Int, before: Float, after: Float) {
            if (before == after) return
            if (ensureControllerAttached()) setAxis(id, (after * 32767f).toInt().coerceIn(-32767, 32767).toShort())
        }
        axis(ControlId.axis_left_x, previous.leftX, next.leftX)
        axis(ControlId.axis_left_y, previous.leftY, next.leftY)
        axis(ControlId.axis_right_x, previous.rightX, next.rightX)
        axis(ControlId.axis_right_y, previous.rightY, next.rightY)
    }

    fun sendTouchState(mode: Int) {
        if (ensureControllerAttached()) setTouchState(mode)
    }

    fun setTouchControlsActive(active: Boolean) {
        if (touchControlsRuntimeActive == active) return
        touchControlsRuntimeActive = active
        syncControllerAttachment()
    }

    fun setIsInEditMode(edit: Boolean) {
        overlayEditMode = edit
        if (edit) {
            emulator?.requestOverlayMenuButtonReveal()
        }
    }

    fun resetButtonPlacement() {
        persistConfig(
            latestConfig.copy(
                overlayScale = DEFAULT_OVERLAY_SCALE,
                overlayOpacity = DEFAULT_OVERLAY_OPACITY
            )
        )
    }

    fun setScale(scale: Float) {
        persistConfig(latestConfig.copy(overlayScale = scale))
    }

    fun setOpacity(opacity: Int) {
        persistConfig(latestConfig.copy(overlayOpacity = opacity.coerceIn(10, 100)))
    }

    fun dispose() {
        synchronized(remapLock) {
            rawPad = InputRemapper.PadState.NEUTRAL
            emittedPad = InputRemapper.PadState.NEUTRAL
        }
        InputRemapper.release(InputRemapper.CHANNEL_TOUCH)
        controllerAttachment.synchronize(
            shouldAttach = false,
            attach = ::attachController,
            detach = ::detachController
        )
    }

    private fun persistConfig(config: VitaCoreConfig) {
        latestConfig = config
        overlayScale = config.overlayScale
        overlayOpacity = config.overlayOpacity.coerceIn(10, 100)
        repository.savePreservingDriverOverride(emulator?.currentGameIdOrIntent().orEmpty(), config)
        syncControllerAttachment()
    }

    private fun syncControllerAttachment() {
        // The native session drops the virtual controller on an in-process relaunch
        // (LoadExec), which Kotlin cannot see; reconcile before deciding to attach.
        if (controllerAttachment.isAttached && !isControllerAttached()) {
            controllerAttachment.forgetAttachment()
        }
        controllerAttachment.synchronize(
            shouldAttach = effectiveOverlayMask != 0,
            attach = ::attachController,
            detach = ::detachController
        )
    }

    private fun buildDisplayMask(config: VitaCoreConfig): Int {
        if (!config.enableGamepadOverlay) {
            return 0
        }
        var mask = OVERLAY_MASK_BASIC
        if (config.pstvMode) {
            mask = mask or OVERLAY_MASK_L2R2
        }
        if (config.overlayShowTouchSwitch) {
            mask = mask or OVERLAY_MASK_TOUCH_SCREEN_SWITCH
        }
        return mask
    }

    external fun attachController(): Boolean

    external fun detachController()

    external fun isControllerAttached(): Boolean

    external fun setAxis(axis: Int, value: Short)

    external fun setButton(button: Int, value: Boolean)

    external fun setTouchState(mode: Int)

    companion object {
        const val OVERLAY_MASK_BASIC = 1
        const val OVERLAY_MASK_L2R2 = 2
        const val OVERLAY_MASK_TOUCH_SCREEN_SWITCH = 4

        private const val DEFAULT_OVERLAY_SCALE = 0.9f
        private const val DEFAULT_OVERLAY_OPACITY = 100
    }

    object ControlId {
        const val a = 0
        const val b = 1
        const val x = 2
        const val y = 3
        const val select = 4
        const val guide = 5
        const val start = 6
        const val l1 = 9
        const val r1 = 10
        const val dup = 11
        const val ddown = 12
        const val dleft = 13
        const val dright = 14
        const val l2 = -4
        const val r2 = -5
        const val touch = 1024
        const val axis_left_x = 0
        const val axis_left_y = 1
        const val axis_right_x = 2
        const val axis_right_y = 3
    }
}
