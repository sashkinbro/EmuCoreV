package com.sbro.emucorev.core.vita

import android.content.Context
import android.os.Build
import android.os.VibrationEffect
import android.os.Vibrator
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import com.sbro.emucorev.core.GamepadBindingRules
import com.sbro.emucorev.core.GamepadBindings
import com.sbro.emucorev.core.VitaCoreConfig
import com.sbro.emucorev.core.input.InputDeviceClassifier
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
        val axes: List<InputDevice.MotionRange>,
    ) {
        val keysDown = mutableSetOf<Pair<Int, Int>>()
        val motion = mutableMapOf<Int, Float>()
        val axisButtonsDown = mutableSetOf<Int>()
        var buttons = 0
        val outputAxes = IntArray(6)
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

    private fun controllerIds(): List<Int> =
        InputDevice.getDeviceIds().sorted().filter(InputDeviceClassifier::isPhysicalGameController)

    fun connectedControllers(pstvMode: Boolean, inGame: Boolean): Map<Int, String> =
        controllerIds().mapIndexedNotNull { index, id ->
            val port = when {
                !pstvMode -> index
                inGame -> HostBridge.padPort(id)
                else -> index
            }
            InputDevice.getDevice(id)?.name?.takeIf { port >= 0 }?.let { port to it }
        }.toMap()

    fun controllerPort(device: InputDevice?, pstvMode: Boolean, inGame: Boolean): Int? {
        if (device == null || device.isVirtual) return null
        val controllers = controllerIds()
        val id = device.id.takeIf { it in controllers } ?: siblingController(device, controllers) ?: return null
        val port = if (pstvMode && inGame) HostBridge.padPort(id) else controllers.indexOf(id)
        return GamepadBindingRules.layoutPort(pstvMode, port).takeIf { it >= 0 }
    }

    private fun siblingController(device: InputDevice, controllers: Collection<Int>): Int? {
        if (device.isVirtual || device.vendorId == 0 ||
            device.sources and InputDevice.SOURCE_KEYBOARD != InputDevice.SOURCE_KEYBOARD
        ) {
            return null
        }
        val matches = controllers.mapNotNull(InputDevice::getDevice).filter {
            it.vendorId == device.vendorId && it.productId == device.productId
        }
        return (matches.singleOrNull { it.descriptor == device.descriptor } ?: matches.singleOrNull())?.id
    }

    /** Registers new gamepads with the core and drops the ones that went away. Safe from any thread. */
    fun poll() {
        synchronized(lock) {
            val controllers = controllerIds()
            val ids = InputDevice.getDeviceIds().toSet()
            val gone = pads.keys.filter { it !in controllers }
            for (id in gone) {
                pads.remove(id)
                HostBridge.padRemoved(id)
            }
            for (id in controllers) {
                if (id in pads) continue
                val device = InputDevice.getDevice(id) ?: continue
                var canRumble = false
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                    canRumble = device.vibratorManager.vibratorIds.isNotEmpty()
                }
                val dualshock = device.vendorId == SONY_VENDOR_ID && device.productId in DUALSHOCK_PRODUCT_IDS
                pads[id] = Pad(id, stickRanges(device))
                HostBridge.padAdded(id, device.name, canRumble, dualshock)
            }
            for (pad in pads.values) {
                if (pad.keysDown.removeAll { it.first !in ids }) sendPadState(pad)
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
    fun onKey(event: KeyEvent): Boolean {
        synchronized(lock) {
            val source = event.device ?: return false
            val pad = pads[source.id] ?: siblingController(source, pads.keys)?.let(pads::get) ?: return false
            val key = GamepadBindingRules.physicalKey(event)
            val bindings = RuntimeSettings.bindings(pad.deviceId)
            val custom = key in bindings.values
            if (source.id != pad.deviceId && !custom) return false
            if (!custom && buttonOf(key) == null && key != KeyEvent.KEYCODE_BUTTON_L2 && key != KeyEvent.KEYCODE_BUTTON_R2) {
                return false
            }
            when (event.action) {
                KeyEvent.ACTION_DOWN -> if (event.repeatCount == 0) pad.keysDown.add(source.id to key)
                KeyEvent.ACTION_UP -> pad.keysDown.remove(source.id to key)
                else -> return false
            }
            sendPadState(pad, bindings)
            return true
        }
    }

    /** Joystick motion (sticks, triggers, hat). Returns true when the event belongs to a registered pad. */
    fun onMotion(event: MotionEvent): Boolean {
        synchronized(lock) {
            val pad = pads[event.deviceId] ?: return false
            if (event.actionMasked != MotionEvent.ACTION_MOVE) return true
            pad.motion.clear()
            for ((axis, range) in pad.axes.take(4).withIndex()) {
                val mapped = RuntimeSettings.mapStick(signedAxis(event, range))
                if (mapped != 0f) pad.motion[GamepadBindingRules.stickCode(axis, mapped > 0)] = abs(mapped)
            }
            for ((code, amount) in triggerValues(event, pad.axes)) {
                pad.motion[code] = if (amount >= RuntimeSettings.triggerThreshold()) amount else 0f
            }
            hatKeys(event).forEach { pad.motion[it] = 1f }
            val bindings = RuntimeSettings.bindings(pad.deviceId)
            for (code in bindings.values) {
                val axis = GamepadBindingRules.buttonAxis(code) ?: continue
                val value = event.getAxisValue(axis)
                val pressed = value > if (code in pad.axisButtonsDown) 0.35f else 0.65f
                if (pressed) {
                    pad.axisButtonsDown.add(code)
                    pad.motion[code] = 1f
                } else pad.axisButtonsDown.remove(code)
            }
            sendPadState(pad, bindings)
            return true
        }
    }

    private fun sendPadState(pad: Pad, bindings: Map<String, Int> = RuntimeSettings.bindings(pad.deviceId)) {
        val profile = RuntimeSettings.buttonProfile()
        var buttons = 0
        val positiveAxes = FloatArray(6)
        val negativeAxes = FloatArray(4)
        fun add(code: Int, value: Float) {
            val target = GamepadBindingRules.targetForKey(code, bindings, profile) ?: return
            when {
                GamepadBindingRules.isStickCode(target) -> {
                    val physicalAxis = GamepadBindingRules.stickAxis(target)
                    val axis = if (target == code && code !in bindings.values && RuntimeSettings.swapSticks()) {
                        physicalAxis xor 2
                    } else physicalAxis
                    val negative = (GamepadBindingRules.stickSign(target) < 0) xor RuntimeSettings.isInverted(axis)
                    val direction = if (negative) negativeAxes else positiveAxes
                    direction[axis] = maxOf(direction[axis], value)
                }
                target == KeyEvent.KEYCODE_BUTTON_L2 -> positiveAxes[AXIS_LEFT_TRIGGER] = maxOf(positiveAxes[AXIS_LEFT_TRIGGER], value)
                target == KeyEvent.KEYCODE_BUTTON_R2 -> positiveAxes[AXIS_RIGHT_TRIGGER] = maxOf(positiveAxes[AXIS_RIGHT_TRIGGER], value)
                value > 0.5f -> buttonOf(target)?.let { buttons = buttons or (1 shl it) }
            }
        }
        pad.motion.forEach(::add)
        pad.keysDown.forEach { (_, code) -> add(code, 1f) }
        for (button in BUTTON_SOUTH..BUTTON_DPAD_RIGHT) {
            val bit = 1 shl button
            if ((pad.buttons xor buttons) and bit != 0) {
                HostBridge.padButton(pad.deviceId, button, buttons and bit != 0)
            }
        }
        pad.buttons = buttons
        for (axis in positiveAxes.indices) {
            val value = ((positiveAxes[axis] - negativeAxes.getOrElse(axis) { 0f }) * 32767f).toInt()
            if (pad.outputAxes[axis] != value) {
                pad.outputAxes[axis] = value
                HostBridge.padAxis(pad.deviceId, axis, value)
            }
        }
    }

    fun updateRuntimeInputSettings(config: VitaCoreConfig) {
        synchronized(lock) {
            if (RuntimeSettings.update(config)) {
                for (pad in pads.values) {
                    pad.keysDown.clear()
                    pad.motion.clear()
                    pad.axisButtonsDown.clear()
                    sendPadState(pad)
                }
            }
        }
    }

    class MotionBindingCapture {
        private val baselines = mutableMapOf<Int, Float>()

        fun key(event: MotionEvent): Int? {
            val device = event.device ?: return null
            if (event.actionMasked != MotionEvent.ACTION_MOVE || !event.isFromSource(InputDevice.SOURCE_JOYSTICK)) {
                return null
            }
            val ranges = stickRanges(device)
            triggerValues(event, ranges).maxByOrNull { it.second }?.takeIf { it.second > 0.65f }?.let { return it.first }
            hatKeys(event).firstOrNull()?.let { return it }
            val sticks = ranges.take(4).map { signedAxis(event, it) }
            sticks.indices.maxByOrNull { abs(sticks[it]) }?.let { index ->
                if (abs(sticks[index]) > 0.65f) return GamepadBindingRules.stickCode(index, sticks[index] > 0)
            }
            for (axis in GamepadBindingRules.buttonAxes) {
                val value = event.getAxisValue(axis)
                val baseline = minOf(baselines[axis] ?: value, value)
                baselines[axis] = baseline
                if (baseline <= 0.35f && value > 0.65f && value - baseline > 0.5f) {
                    return GamepadBindingRules.axisCode(axis)
                }
            }
            return null
        }
    }

    private val orderedStickAxes = listOf(
        MotionEvent.AXIS_X, MotionEvent.AXIS_Y, MotionEvent.AXIS_RX, MotionEvent.AXIS_RY,
        MotionEvent.AXIS_Z, MotionEvent.AXIS_RZ
    )

    private fun stickRanges(device: InputDevice): List<InputDevice.MotionRange> =
        orderedStickAxes.mapNotNull { axis -> device.getMotionRange(axis, InputDevice.SOURCE_JOYSTICK) }

    private fun signedAxis(event: MotionEvent, range: InputDevice.MotionRange): Float {
        val raw = event.getAxisValue(range.axis)
        return if (range.range > 0f) ((raw - range.min) / range.range * 2f - 1f).coerceIn(-1f, 1f) else raw
    }

    private fun triggerValues(event: MotionEvent, ranges: List<InputDevice.MotionRange>): List<Pair<Int, Float>> {
        fun amount(axis: Int, fallback: Int, rangeIndex: Int): Float? {
            val device = event.device ?: return null
            val range = device.getMotionRange(axis, event.source) ?: device.getMotionRange(fallback, event.source)
                ?: ranges.getOrNull(rangeIndex) ?: return null
            return ((signedAxis(event, range) + 1f) / 2f).coerceIn(0f, 1f)
        }
        return listOfNotNull(
            amount(MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_BRAKE, 4)?.let { KeyEvent.KEYCODE_BUTTON_L2 to it },
            amount(MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_GAS, 5)?.let { KeyEvent.KEYCODE_BUTTON_R2 to it }
        )
    }

    private fun hatKeys(event: MotionEvent): List<Int> = buildList(2) {
        val x = event.getAxisValue(MotionEvent.AXIS_HAT_X).roundToInt()
        val y = event.getAxisValue(MotionEvent.AXIS_HAT_Y).roundToInt()
        if (x != 0) add(if (x < 0) KeyEvent.KEYCODE_DPAD_LEFT else KeyEvent.KEYCODE_DPAD_RIGHT)
        if (y != 0) add(if (y < 0) KeyEvent.KEYCODE_DPAD_UP else KeyEvent.KEYCODE_DPAD_DOWN)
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
        appContext?.getSystemService(Vibrator::class.java)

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
        KeyEvent.KEYCODE_BUTTON_MODE -> BUTTON_GUIDE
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

    /** The user's gamepad settings, applied before anything reaches the core. */
    private object RuntimeSettings {
        @Volatile
        private var cached = Values()

        private data class Values(
            val deadzone: Float = 0.15f,
            val triggerThreshold: Float = 0.12f,
            val buttonProfile: String = VitaCoreConfig.GAMEPAD_PROFILE_STANDARD,
            val pstvMode: Boolean = false,
            val bindings: GamepadBindings = emptyMap(),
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

        fun update(config: VitaCoreConfig): Boolean {
            val before = cached
            cached = Values(
                deadzone = config.gamepadDeadzone,
                triggerThreshold = config.gamepadTriggerThreshold,
                buttonProfile = config.gamepadButtonProfile,
                pstvMode = config.pstvMode,
                bindings = config.gamepadBindings,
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
            return before.bindings != cached.bindings || before.buttonProfile != cached.buttonProfile ||
                before.pstvMode != cached.pstvMode
        }

        fun vibrationEnabled(): Boolean = cached.vibration
        fun deviceVibrationFallbackEnabled(): Boolean = cached.deviceVibrationFallback
        fun scaleVibration(intensity: Float): Float = (intensity * (cached.vibrationStrength.coerceIn(0, 100) / 100f)).coerceIn(0f, 1f)

        fun bindings(deviceId: Int): Map<String, Int> {
            val settings = cached
            if (settings.bindings.isEmpty()) return emptyMap()
            val port = if (settings.pstvMode) HostBridge.padPort(deviceId) else 0
            return settings.bindings[port].orEmpty()
        }
        fun buttonProfile(): String = cached.buttonProfile
        fun triggerThreshold(): Float = cached.triggerThreshold
        fun swapSticks(): Boolean = cached.swapSticks

        fun mapStick(value: Float): Float {
            val settings = cached
            return (applyDeadzone(value, settings.deadzone) * settings.analogMultiplier).coerceIn(-1f, 1f)
        }

        fun isInverted(axis: Int): Boolean = when (axis) {
            0 -> cached.invertLeftX
            1 -> cached.invertLeftY
            2 -> cached.invertRightX
            3 -> cached.invertRightY
            else -> false
        }

        private fun applyDeadzone(value: Float, deadzone: Float): Float {
            val magnitude = abs(value)
            if (magnitude <= deadzone) return 0f
            return ((magnitude - deadzone) / (1f - deadzone).coerceAtLeast(0.01f)) * value.sign
        }
    }
}
