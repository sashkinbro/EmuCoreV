package com.sbro.emucorev.core.vita

import android.content.Context
import android.os.Build
import android.os.VibrationEffect
import android.os.Vibrator
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import com.sbro.emucorev.core.VitaCoreConfig
import kotlin.math.abs
import kotlin.math.roundToInt
import kotlin.math.sign

/**
 * The gamepads of the device as the core sees them: Android input devices turned into pad registrations, buttons and
 * axes (hostio), plus the rumble and the phone vibrator the core drives. The button and axis numbers are the ones the
 * configuration stores (see hostio.h).
 */
object HostGamepads {
    private const val BUTTON_SOUTH = 0
    private const val BUTTON_EAST = 1
    private const val BUTTON_WEST = 2
    private const val BUTTON_NORTH = 3
    private const val BUTTON_BACK = 4
    private const val BUTTON_GUIDE = 5
    private const val BUTTON_START = 6
    private const val BUTTON_LEFT_STICK = 7
    private const val BUTTON_RIGHT_STICK = 8
    private const val BUTTON_LEFT_SHOULDER = 9
    private const val BUTTON_RIGHT_SHOULDER = 10
    private const val BUTTON_DPAD_UP = 11
    private const val BUTTON_DPAD_DOWN = 12
    private const val BUTTON_DPAD_LEFT = 13
    private const val BUTTON_DPAD_RIGHT = 14

    private const val AXIS_LEFT_TRIGGER = 4
    private const val AXIS_RIGHT_TRIGGER = 5

    private const val SONY_VENDOR_ID = 0x054c
    private val DUALSHOCK_PRODUCT_IDS = setOf(0x05c4, 0x09cc, 0x0ba0, 0x0ce6, 0x0df2)

    private class Pad(
        val deviceId: Int,
        /** Axes of the joystick source, sorted the way the roles below are assigned (index 0 = left stick X). */
        val axes: List<InputDevice.MotionRange>,
        val hats: List<InputDevice.MotionRange>,
    ) {
        var hatX = 0
        var hatY = 0
    }

    private val lock = Any()
    private val pads = HashMap<Int, Pad>()

    @Volatile
    private var appContext: Context? = null

    fun initialize(context: Context) {
        appContext = context.applicationContext
    }

    /** True for an input device that is, or acts like, a gamepad. */
    fun isGamepadSource(deviceId: Int): Boolean {
        if (deviceId < 0) return false
        val device = InputDevice.getDevice(deviceId) ?: return false
        val sources = device.sources
        return (sources and InputDevice.SOURCE_CLASS_JOYSTICK) != 0 ||
            (sources and InputDevice.SOURCE_DPAD) == InputDevice.SOURCE_DPAD ||
            (sources and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
    }

    /** Registers new gamepads with the core and drops the ones that went away. Safe from any thread. */
    fun poll() {
        synchronized(lock) {
            val ids = InputDevice.getDeviceIds().toSet()
            for (id in ids) {
                if (pads.containsKey(id) || !isGamepadSource(id)) continue
                val device = InputDevice.getDevice(id) ?: continue
                // Fingerprint sensors and similar uinput devices report as controllers.
                if (device.name.startsWith("uinput-") || device.name.startsWith("gf_")) continue
                val faceButtons = device.hasKeys(
                    KeyEvent.KEYCODE_BUTTON_A,
                    KeyEvent.KEYCODE_BUTTON_B,
                    KeyEvent.KEYCODE_BUTTON_X,
                    KeyEvent.KEYCODE_BUTTON_Y,
                )
                // Without a face button there is no way to tell what the device is (a remote, a sensor).
                if (faceButtons.none { it }) continue

                val ranges = device.motionRanges.toMutableList()
                ranges.sortWith(RangeComparator)
                val axes = ArrayList<InputDevice.MotionRange>()
                val hats = ArrayList<InputDevice.MotionRange>()
                for (range in ranges) {
                    if ((range.source and InputDevice.SOURCE_CLASS_JOYSTICK) == 0) continue
                    if (range.axis == MotionEvent.AXIS_HAT_X || range.axis == MotionEvent.AXIS_HAT_Y) hats.add(range) else axes.add(range)
                }
                var canRumble = false
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                    canRumble = device.vibratorManager.vibratorIds.isNotEmpty()
                }
                val dualshock = device.vendorId == SONY_VENDOR_ID && device.productId in DUALSHOCK_PRODUCT_IDS
                pads[id] = Pad(id, axes, hats)
                HostBridge.padAdded(id, device.name, canRumble, dualshock)
            }
            val gone = pads.keys.filter { it !in ids || !isGamepadSource(it) }
            for (id in gone) {
                pads.remove(id)
                HostBridge.padRemoved(id)
            }
        }
    }

    /** Releases every pad: the session ends and the next one registers them again. */
    fun clear() {
        synchronized(lock) {
            for (id in pads.keys.toList()) HostBridge.padRemoved(id)
            pads.clear()
        }
    }

    /** A key of a gamepad. Returns true when the key is a pad button (it is then not a keyboard key). */
    fun onKey(deviceId: Int, keyCode: Int, down: Boolean): Boolean {
        synchronized(lock) {
            if (!pads.containsKey(deviceId)) return false
            val mapped = RuntimeSettings.mapButton(keyCode)
            when (mapped) {
                KeyEvent.KEYCODE_BUTTON_L2 -> {
                    HostBridge.padAxis(deviceId, AXIS_LEFT_TRIGGER, if (down) 32767 else 0)
                    return true
                }
                KeyEvent.KEYCODE_BUTTON_R2 -> {
                    HostBridge.padAxis(deviceId, AXIS_RIGHT_TRIGGER, if (down) 32767 else 0)
                    return true
                }
            }
            val button = buttonOf(mapped) ?: return false
            HostBridge.padButton(deviceId, button, down)
            return true
        }
    }

    /** Joystick motion (sticks, triggers, hat). Returns true when the event belongs to a registered pad. */
    fun onMotion(event: MotionEvent): Boolean {
        synchronized(lock) {
            val pad = pads[event.deviceId] ?: return false
            if (event.actionMasked != MotionEvent.ACTION_MOVE) return true
            val pointer = event.actionIndex
            for (index in pad.axes.indices) {
                val range = pad.axes[index]
                val role = RuntimeSettings.targetAxisIndex(range.axis, pad.axes, index)
                val raw = event.getAxisValue(range.axis, pointer)
                val value = if (range.range > 0f) (raw - range.min) / range.range * 2.0f - 1.0f else raw
                val mapped = RuntimeSettings.mapAxis(range.axis, value)
                when (role) {
                    0, 1, 2, 3 -> HostBridge.padAxis(pad.deviceId, role, (mapped.coerceIn(-1f, 1f) * 32767f).toInt())
                    AXIS_LEFT_TRIGGER, AXIS_RIGHT_TRIGGER ->
                        HostBridge.padAxis(pad.deviceId, role, (((mapped + 1f) / 2f).coerceIn(0f, 1f) * 32767f).toInt())
                }
            }
            if (pad.hats.size >= 2) {
                val x = event.getAxisValue(pad.hats[0].axis, pointer).roundToInt().coerceIn(-1, 1)
                val y = event.getAxisValue(pad.hats[1].axis, pointer).roundToInt().coerceIn(-1, 1)
                if (x != pad.hatX) {
                    HostBridge.padButton(pad.deviceId, BUTTON_DPAD_LEFT, x < 0)
                    HostBridge.padButton(pad.deviceId, BUTTON_DPAD_RIGHT, x > 0)
                    pad.hatX = x
                }
                if (y != pad.hatY) {
                    HostBridge.padButton(pad.deviceId, BUTTON_DPAD_UP, y < 0)
                    HostBridge.padButton(pad.deviceId, BUTTON_DPAD_DOWN, y > 0)
                    pad.hatY = y
                }
            }
            return true
        }
    }

    fun updateRuntimeInputSettings(config: VitaCoreConfig) {
        RuntimeSettings.update(config)
    }

    // The guest's rumble for one pad (low = heavy motor, high = light motor), 0..1 each; both 0 stops.
    fun rumble(deviceId: Int, low: Float, high: Float, lengthMs: Int) {
        if (!RuntimeSettings.vibrationEnabled()) return
        val scaledLow = RuntimeSettings.scaleVibration(low)
        val scaledHigh = RuntimeSettings.scaleVibration(high)
        if (scaledLow <= 0f && scaledHigh <= 0f) {
            stopPad(deviceId)
            return
        }
        val handled = rumblePad(deviceId, scaledLow, scaledHigh, lengthMs)
        if (!handled && RuntimeSettings.deviceVibrationFallbackEnabled()) {
            val fallback = ((scaledLow * 0.6f) + (scaledHigh * 0.4f)).coerceIn(0f, 1f)
            vibrate(phoneVibrator(), fallback, lengthMs)
        }
    }

    // The phone vibrator; the user's switch, strength and fallback setting apply.
    fun vibratePhone(strength: Float, lengthMs: Int) {
        if (!RuntimeSettings.vibrationEnabled() || !RuntimeSettings.deviceVibrationFallbackEnabled()) return
        val scaled = RuntimeSettings.scaleVibration(strength)
        val vibrator = phoneVibrator() ?: return
        if (scaled <= 0f) {
            vibrator.cancel()
            return
        }
        vibrate(vibrator, scaled, lengthMs)
    }

    private fun phoneVibrator(): Vibrator? =
        appContext?.getSystemService(Context.VIBRATOR_SERVICE) as? Vibrator

    private fun rumblePad(deviceId: Int, low: Float, high: Float, lengthMs: Int): Boolean {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.S) return false
        val device = InputDevice.getDevice(deviceId) ?: return false
        val manager = device.vibratorManager
        val ids = manager.vibratorIds
        return when {
            ids.size >= 2 -> {
                vibrate(manager.getVibrator(ids[0]), low, lengthMs)
                vibrate(manager.getVibrator(ids[1]), high, lengthMs)
                true
            }
            ids.size == 1 -> {
                vibrate(manager.getVibrator(ids[0]), (low * 0.6f) + (high * 0.4f), lengthMs)
                true
            }
            else -> false
        }
    }

    private fun stopPad(deviceId: Int) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            InputDevice.getDevice(deviceId)?.vibratorManager?.cancel()
        }
        phoneVibrator()?.cancel()
    }

    private fun vibrate(vibrator: Vibrator?, intensity: Float, lengthMs: Int) {
        if (vibrator == null) return
        val value = (intensity.coerceIn(0f, 1f) * 255).roundToInt().coerceAtMost(255)
        if (value < 1) {
            vibrator.cancel()
            return
        }
        try {
            vibrator.vibrate(VibrationEffect.createOneShot(lengthMs.toLong(), value))
        } catch (_: Exception) {
            @Suppress("DEPRECATION")
            vibrator.vibrate(lengthMs.toLong())
        }
    }

    private fun buttonOf(keyCode: Int): Int? = when (keyCode) {
        KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_DPAD_CENTER -> BUTTON_SOUTH
        KeyEvent.KEYCODE_BUTTON_B -> BUTTON_EAST
        KeyEvent.KEYCODE_BUTTON_X -> BUTTON_WEST
        KeyEvent.KEYCODE_BUTTON_Y -> BUTTON_NORTH
        KeyEvent.KEYCODE_BACK, KeyEvent.KEYCODE_BUTTON_SELECT -> BUTTON_BACK
        // The guide button is not reliable before Android 11.
        KeyEvent.KEYCODE_BUTTON_MODE -> if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) BUTTON_GUIDE else null
        KeyEvent.KEYCODE_MENU, KeyEvent.KEYCODE_BUTTON_START -> BUTTON_START
        KeyEvent.KEYCODE_BUTTON_THUMBL -> BUTTON_LEFT_STICK
        KeyEvent.KEYCODE_BUTTON_THUMBR -> BUTTON_RIGHT_STICK
        KeyEvent.KEYCODE_BUTTON_L1 -> BUTTON_LEFT_SHOULDER
        KeyEvent.KEYCODE_BUTTON_R1 -> BUTTON_RIGHT_SHOULDER
        KeyEvent.KEYCODE_DPAD_UP -> BUTTON_DPAD_UP
        KeyEvent.KEYCODE_DPAD_DOWN -> BUTTON_DPAD_DOWN
        KeyEvent.KEYCODE_DPAD_LEFT -> BUTTON_DPAD_LEFT
        KeyEvent.KEYCODE_DPAD_RIGHT -> BUTTON_DPAD_RIGHT
        else -> null
    }

    /**
     * The order the axis roles are assigned in: X, Y, then the right stick, then the triggers. Z and RZ sort behind RX and
     * RY (so a pad that reports its right stick as Z/RZ and its triggers as RX/RY lines up), and GAS/BRAKE swap.
     */
    private object RangeComparator : Comparator<InputDevice.MotionRange> {
        override fun compare(arg0: InputDevice.MotionRange, arg1: InputDevice.MotionRange): Int = key(arg0.axis) - key(arg1.axis)

        private fun key(axis: Int): Int {
            var value = when (axis) {
                MotionEvent.AXIS_GAS -> MotionEvent.AXIS_BRAKE
                MotionEvent.AXIS_BRAKE -> MotionEvent.AXIS_GAS
                else -> axis
            }
            if (value == MotionEvent.AXIS_Z) {
                value = MotionEvent.AXIS_RZ - 1
            } else if (value > MotionEvent.AXIS_Z && value < MotionEvent.AXIS_RZ) {
                --value
            }
            return value
        }
    }

    /** The user's gamepad settings, applied before anything reaches the core. */
    private object RuntimeSettings {
        @Volatile
        private var cached = Values()

        private data class Values(
            val deadzone: Float = 0.15f,
            val triggerThreshold: Float = 0.12f,
            val buttonProfile: String = VitaCoreConfig.GAMEPAD_PROFILE_STANDARD,
            val vibration: Boolean = true,
            val vibrationStrength: Int = 100,
            val deviceVibrationFallback: Boolean = true,
            val swapSticks: Boolean = false,
            val invertLeftX: Boolean = false,
            val invertLeftY: Boolean = false,
            val invertRightX: Boolean = false,
            val invertRightY: Boolean = false,
            val analogMultiplier: Float = 1.0f,
        )

        fun update(config: VitaCoreConfig) {
            cached = Values(
                deadzone = config.gamepadDeadzone,
                triggerThreshold = config.gamepadTriggerThreshold,
                buttonProfile = config.gamepadButtonProfile,
                vibration = config.gamepadVibration,
                vibrationStrength = config.gamepadVibrationStrength,
                deviceVibrationFallback = config.deviceVibrationFallback,
                swapSticks = config.gamepadSwapSticks,
                invertLeftX = config.gamepadInvertLeftX,
                invertLeftY = config.gamepadInvertLeftY,
                invertRightX = config.gamepadInvertRightX,
                invertRightY = config.gamepadInvertRightY,
                analogMultiplier = config.analogMultiplier,
            )
        }

        fun vibrationEnabled(): Boolean = cached.vibration
        fun deviceVibrationFallbackEnabled(): Boolean = cached.deviceVibrationFallback
        fun scaleVibration(intensity: Float): Float = (intensity * (cached.vibrationStrength.coerceIn(0, 100) / 100f)).coerceIn(0f, 1f)

        fun mapButton(keycode: Int): Int {
            return when (cached.buttonProfile) {
                VitaCoreConfig.GAMEPAD_PROFILE_SWAP_CROSS_CIRCLE -> when (keycode) {
                    KeyEvent.KEYCODE_BUTTON_A -> KeyEvent.KEYCODE_BUTTON_B
                    KeyEvent.KEYCODE_BUTTON_B -> KeyEvent.KEYCODE_BUTTON_A
                    else -> keycode
                }
                VitaCoreConfig.GAMEPAD_PROFILE_NINTENDO_FACE -> when (keycode) {
                    KeyEvent.KEYCODE_BUTTON_A -> KeyEvent.KEYCODE_BUTTON_B
                    KeyEvent.KEYCODE_BUTTON_B -> KeyEvent.KEYCODE_BUTTON_A
                    KeyEvent.KEYCODE_BUTTON_X -> KeyEvent.KEYCODE_BUTTON_Y
                    KeyEvent.KEYCODE_BUTTON_Y -> KeyEvent.KEYCODE_BUTTON_X
                    else -> keycode
                }
                else -> keycode
            }
        }

        fun targetAxisIndex(axis: Int, axes: List<InputDevice.MotionRange>, fallback: Int): Int {
            if (!cached.swapSticks) return fallback
            val targetAxis = when (axis) {
                MotionEvent.AXIS_X -> MotionEvent.AXIS_Z
                MotionEvent.AXIS_Y -> MotionEvent.AXIS_RZ
                MotionEvent.AXIS_Z -> MotionEvent.AXIS_X
                MotionEvent.AXIS_RZ -> MotionEvent.AXIS_Y
                else -> axis
            }
            for (i in axes.indices) {
                if (axes[i].axis == targetAxis) return i
            }
            return fallback
        }

        fun mapAxis(axis: Int, value: Float): Float {
            val settings = cached
            val isStick = axis == MotionEvent.AXIS_X ||
                axis == MotionEvent.AXIS_Y ||
                axis == MotionEvent.AXIS_Z ||
                axis == MotionEvent.AXIS_RZ
            val isTrigger = axis == MotionEvent.AXIS_LTRIGGER ||
                axis == MotionEvent.AXIS_RTRIGGER ||
                axis == MotionEvent.AXIS_GAS ||
                axis == MotionEvent.AXIS_BRAKE

            val thresholded = when {
                isStick -> applyDeadzone(value, settings.deadzone) * settings.analogMultiplier
                isTrigger -> {
                    val amount = ((value + 1f) / 2f).coerceIn(0f, 1f)
                    if (amount < settings.triggerThreshold) -1f else value
                }
                else -> value
            }.coerceIn(-1f, 1f)

            val invert = when (axis) {
                MotionEvent.AXIS_X -> if (settings.swapSticks) settings.invertRightX else settings.invertLeftX
                MotionEvent.AXIS_Y -> if (settings.swapSticks) settings.invertRightY else settings.invertLeftY
                MotionEvent.AXIS_Z -> if (settings.swapSticks) settings.invertLeftX else settings.invertRightX
                MotionEvent.AXIS_RZ -> if (settings.swapSticks) settings.invertLeftY else settings.invertRightY
                else -> false
            }
            return if (invert) -thresholded else thresholded
        }

        private fun applyDeadzone(value: Float, deadzone: Float): Float {
            val magnitude = abs(value)
            if (magnitude <= deadzone) return 0f
            return ((magnitude - deadzone) / (1f - deadzone).coerceAtLeast(0.01f)) * value.sign
        }
    }
}
