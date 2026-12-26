// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import android.view.KeyEvent
import android.view.MotionEvent

typealias GamepadBindings = Map<Int, Map<String, Int>>

/** EmuCoreX's one-button-per-action mapping, with sparse per-game overrides. */
object GamepadBindingRules {
    const val PSTV_PORT_COUNT = 4
    private const val SCAN_CODE_BASE = 0x10000
    private const val AXIS_CODE_BASE = 0x20000
    private const val STICK_CODE_BASE = 0x30000

    data class Action(val id: String, val keyCode: Int)

    val actions = listOf(
        Action("cross", KeyEvent.KEYCODE_BUTTON_A),
        Action("circle", KeyEvent.KEYCODE_BUTTON_B),
        Action("square", KeyEvent.KEYCODE_BUTTON_X),
        Action("triangle", KeyEvent.KEYCODE_BUTTON_Y),
        Action("l1", KeyEvent.KEYCODE_BUTTON_L1),
        Action("r1", KeyEvent.KEYCODE_BUTTON_R1),
        Action("l2", KeyEvent.KEYCODE_BUTTON_L2),
        Action("r2", KeyEvent.KEYCODE_BUTTON_R2),
        Action("l3", KeyEvent.KEYCODE_BUTTON_THUMBL),
        Action("r3", KeyEvent.KEYCODE_BUTTON_THUMBR),
        Action("select", KeyEvent.KEYCODE_BUTTON_SELECT),
        Action("start", KeyEvent.KEYCODE_BUTTON_START),
        Action("ps", KeyEvent.KEYCODE_BUTTON_MODE),
        Action("dpad_up", KeyEvent.KEYCODE_DPAD_UP),
        Action("dpad_down", KeyEvent.KEYCODE_DPAD_DOWN),
        Action("dpad_left", KeyEvent.KEYCODE_DPAD_LEFT),
        Action("dpad_right", KeyEvent.KEYCODE_DPAD_RIGHT),
        Action("left_stick_up", stickCode(1, false)),
        Action("left_stick_down", stickCode(1, true)),
        Action("left_stick_left", stickCode(0, false)),
        Action("left_stick_right", stickCode(0, true)),
        Action("right_stick_up", stickCode(3, false)),
        Action("right_stick_down", stickCode(3, true)),
        Action("right_stick_left", stickCode(2, false)),
        Action("right_stick_right", stickCode(2, true))
    )
    private val actionsById = actions.associateBy(Action::id)
    private val actionsByCode = actions.associateBy(Action::keyCode)
    private val numberedButtons = actions.take(8).map(Action::keyCode) + listOf(
        KeyEvent.KEYCODE_BUTTON_SELECT, KeyEvent.KEYCODE_BUTTON_START
    )

    private val reservedKeys = setOf(
        KeyEvent.KEYCODE_BACK, KeyEvent.KEYCODE_HOME, KeyEvent.KEYCODE_POWER,
        KeyEvent.KEYCODE_VOLUME_UP, KeyEvent.KEYCODE_VOLUME_DOWN, KeyEvent.KEYCODE_VOLUME_MUTE,
        KeyEvent.KEYCODE_APP_SWITCH, KeyEvent.KEYCODE_ASSIST, KeyEvent.KEYCODE_SLEEP,
        KeyEvent.KEYCODE_WAKEUP, KeyEvent.KEYCODE_CAMERA
    )

    val buttonAxes = (MotionEvent.AXIS_GENERIC_1..MotionEvent.AXIS_GENERIC_16).toList() +
        listOf(MotionEvent.AXIS_THROTTLE, MotionEvent.AXIS_RUDDER)

    fun assign(bindings: Map<String, Int>, actionId: String, keyCode: Int): Map<String, Int> =
        bindings.filterValues { it != keyCode } + (actionId to keyCode)

    fun merge(base: GamepadBindings, overrides: GamepadBindings): GamepadBindings {
        val result = base.toMutableMap()
        overrides.forEach { (pad, bindings) ->
            val replaced = bindings.keys
            var merged = result[pad].orEmpty().filterKeys { it !in replaced }
            bindings.forEach { (action, code) -> merged = assign(merged, action, code) }
            result[pad] = merged
        }
        return result
    }

    fun replacePort(bindings: GamepadBindings, port: Int, mapping: Map<String, Int>): GamepadBindings =
        if (mapping.isEmpty()) bindings - port else bindings + (port to mapping)

    fun encode(bindings: GamepadBindings): String =
        bindings.toSortedMap().flatMap { (pad, player) ->
            player.toSortedMap().map { (action, code) -> "$pad/$action/$code" }
        }.joinToString(",")

    fun decode(raw: String?): GamepadBindings {
        if (raw.isNullOrBlank()) return emptyMap()
        val bindings = mutableMapOf<Int, Map<String, Int>>()
        for (entry in raw.split(',')) {
            val parts = entry.split('/')
            if (parts.size != 3) continue
            val pad = parts[0].toIntOrNull()?.takeIf { it in 0 until PSTV_PORT_COUNT } ?: continue
            val action = parts[1].takeIf { it in actionsById } ?: continue
            val code = parts[2].toIntOrNull()?.takeIf(::isBindingCode) ?: continue
            bindings[pad] = assign(bindings[pad].orEmpty(), action, canonicalKey(code))
        }
        return bindings
    }

    fun captureKey(event: KeyEvent): Int? =
        if (event.keyCode in reservedKeys) null else physicalKey(event).takeIf(::isBindingCode)

    fun physicalKey(event: KeyEvent): Int =
        if (event.keyCode == KeyEvent.KEYCODE_UNKNOWN && event.scanCode > 0) {
            -(SCAN_CODE_BASE or (event.scanCode and 0xFFFF))
        } else {
            canonicalKey(event.keyCode)
        }

    private fun isBindingCode(code: Int): Boolean =
        (code in 1..KeyEvent.getMaxKeyCode() && code !in reservedKeys) ||
            code in -(SCAN_CODE_BASE + 0xFFFF)..-SCAN_CODE_BASE ||
            buttonAxes.any { axisCode(it) == code } || isStickCode(code)

    private fun canonicalKey(code: Int): Int = when (code) {
        KeyEvent.KEYCODE_BACK -> KeyEvent.KEYCODE_BUTTON_SELECT
        KeyEvent.KEYCODE_MENU -> KeyEvent.KEYCODE_BUTTON_START
        KeyEvent.KEYCODE_DPAD_CENTER -> KeyEvent.KEYCODE_BUTTON_A
        in KeyEvent.KEYCODE_BUTTON_1..KeyEvent.KEYCODE_BUTTON_10 -> numberedButtons[code - KeyEvent.KEYCODE_BUTTON_1]
        else -> code
    }

    fun axisCode(axis: Int): Int = AXIS_CODE_BASE or axis
    fun stickCode(axis: Int, positive: Boolean): Int = STICK_CODE_BASE + axis * 2 + if (positive) 1 else 0
    fun isStickCode(code: Int): Boolean = code in STICK_CODE_BASE until STICK_CODE_BASE + 8
    fun stickAxis(code: Int): Int = (code - STICK_CODE_BASE) / 2
    fun stickSign(code: Int): Int = if ((code - STICK_CODE_BASE) % 2 == 0) -1 else 1
    fun scanCode(code: Int): Int? = if (code <= -SCAN_CODE_BASE) (-code) and 0xFFFF else null
    fun buttonAxis(code: Int): Int? = (code - AXIS_CODE_BASE).takeIf { it in buttonAxes }

    fun layoutPort(pstvMode: Boolean, controllerPort: Int): Int = if (pstvMode) controllerPort else 0

    fun targetForKey(code: Int, bindings: Map<String, Int>, profile: String): Int? {
        bindings.entries.firstOrNull { it.value == code }?.let { return actionsById[it.key]?.keyCode }
        val action = actionsByCode[profileKey(code, profile)] ?: return null
        return action.keyCode.takeUnless { action.id in bindings }
    }

    fun shownKey(action: Action, bindings: Map<String, Int>, profile: String): Int? {
        bindings[action.id]?.let { return it }
        val automaticKey = profileKey(action.keyCode, profile)
        return automaticKey.takeIf { targetForKey(it, bindings, profile) == action.keyCode }
    }

    private fun profileKey(code: Int, profile: String): Int = when {
        profile == VitaCoreConfig.GAMEPAD_PROFILE_STANDARD -> code
        code == KeyEvent.KEYCODE_BUTTON_A -> KeyEvent.KEYCODE_BUTTON_B
        code == KeyEvent.KEYCODE_BUTTON_B -> KeyEvent.KEYCODE_BUTTON_A
        profile == VitaCoreConfig.GAMEPAD_PROFILE_NINTENDO_FACE && code == KeyEvent.KEYCODE_BUTTON_X -> KeyEvent.KEYCODE_BUTTON_Y
        profile == VitaCoreConfig.GAMEPAD_PROFILE_NINTENDO_FACE && code == KeyEvent.KEYCODE_BUTTON_Y -> KeyEvent.KEYCODE_BUTTON_X
        else -> code
    }
}
