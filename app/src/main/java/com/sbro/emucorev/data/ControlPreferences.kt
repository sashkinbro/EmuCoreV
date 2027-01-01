// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

import android.content.Context
import android.content.SharedPreferences
import androidx.core.content.edit
import com.sbro.emucorev.core.GamepadBindingRules
import kotlinx.coroutines.channels.awaitClose
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.callbackFlow
import kotlinx.coroutines.flow.distinctUntilChanged
import org.json.JSONObject

/**
 * App-wide control preferences ported from EmuCoreX: touch stick feel, idle dimming, gamepad
 * hotkeys, the game-menu edge handle with its quick-actions dock, and the gamepad player order.
 * A game's own stick feel and dimming live in input-remap.json (see [InputRemapRepository]).
 */
class ControlPreferences(context: Context) {
    private val prefs: SharedPreferences =
        context.applicationContext.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

    private fun <T> observe(keys: Set<String>, read: () -> T): Flow<T> = callbackFlow {
        val listener = SharedPreferences.OnSharedPreferenceChangeListener { _, key ->
            if (key == null || key in keys) trySend(read())
        }
        prefs.registerOnSharedPreferenceChangeListener(listener)
        trySend(read())
        awaitClose { prefs.unregisterOnSharedPreferenceChangeListener(listener) }
    }.distinctUntilChanged()

    // Touch stick feel and idle dimming.
    val touchStickFloatingLeftValue: Boolean get() = prefs.getBoolean(KEY_TOUCH_STICK_FLOATING_LEFT, false)
    val touchStickFloatingRightValue: Boolean get() = prefs.getBoolean(KEY_TOUCH_STICK_FLOATING_RIGHT, false)
    val touchStickDeadzoneValue: Int
        get() = prefs.getInt(KEY_TOUCH_STICK_DEADZONE, DEFAULT_TOUCH_STICK_DEADZONE).coerceIn(0, MAX_TOUCH_STICK_DEADZONE)
    val touchStickResponseValue: Int
        get() = prefs.getInt(KEY_TOUCH_STICK_RESPONSE, TOUCH_STICK_RESPONSE_LINEAR)
            .coerceIn(TOUCH_STICK_RESPONSE_LINEAR, TOUCH_STICK_RESPONSE_FAST)
    val touchStickSnap8Value: Boolean get() = prefs.getBoolean(KEY_TOUCH_STICK_SNAP8, false)
    val overlayAutoDimSecondsValue: Int
        get() = prefs.getInt(KEY_OVERLAY_AUTO_DIM_SECONDS, DEFAULT_OVERLAY_AUTO_DIM_SECONDS).coerceIn(0, MAX_OVERLAY_AUTO_DIM_SECONDS)
    val overlayDimOpacityValue: Int
        get() = prefs.getInt(KEY_OVERLAY_DIM_OPACITY, DEFAULT_OVERLAY_DIM_OPACITY).coerceIn(MIN_OVERLAY_DIM_OPACITY, 90)

    /** The app-wide feel as one value (the same shape a game's own override has). */
    val controlFeel: ControlFeelOverride
        get() = ControlFeelOverride(
            floatingLeft = touchStickFloatingLeftValue,
            floatingRight = touchStickFloatingRightValue,
            deadzonePercent = touchStickDeadzoneValue,
            response = touchStickResponseValue,
            snap8 = touchStickSnap8Value,
            autoDimSeconds = overlayAutoDimSecondsValue,
            dimOpacity = overlayDimOpacityValue
        )

    val controlFeelFlow: Flow<ControlFeelOverride>
        get() = observe(FEEL_KEYS) { controlFeel }

    fun setControlFeel(feel: ControlFeelOverride) {
        val clean = feel.sanitized()
        prefs.edit {
            putBoolean(KEY_TOUCH_STICK_FLOATING_LEFT, clean.floatingLeft)
            putBoolean(KEY_TOUCH_STICK_FLOATING_RIGHT, clean.floatingRight)
            putInt(KEY_TOUCH_STICK_DEADZONE, clean.deadzonePercent)
            putInt(KEY_TOUCH_STICK_RESPONSE, clean.response)
            putBoolean(KEY_TOUCH_STICK_SNAP8, clean.snap8)
            putInt(KEY_OVERLAY_AUTO_DIM_SECONDS, clean.autoDimSeconds)
            putInt(KEY_OVERLAY_DIM_OPACITY, clean.dimOpacity)
        }
    }

    /** Touches on the on-screen buttons reach the touch screen of the game too. */
    val touchThroughValue: Boolean get() = prefs.getBoolean(KEY_TOUCH_THROUGH, DEFAULT_TOUCH_THROUGH)
    val touchThrough: Flow<Boolean> get() = observe(setOf(KEY_TOUCH_THROUGH)) { touchThroughValue }
    fun setTouchThrough(enabled: Boolean) = prefs.edit { putBoolean(KEY_TOUCH_THROUGH, enabled) }

    // Gamepad hotkeys (Select + button, or one button).
    val gamepadHotkeysEnabledValue: Boolean get() = prefs.getBoolean(KEY_GAMEPAD_HOTKEYS_ENABLED, false)
    val gamepadHotkeysEnabled: Flow<Boolean> get() = observe(setOf(KEY_GAMEPAD_HOTKEYS_ENABLED)) { gamepadHotkeysEnabledValue }
    fun setGamepadHotkeysEnabled(enabled: Boolean) = prefs.edit { putBoolean(KEY_GAMEPAD_HOTKEYS_ENABLED, enabled) }

    val gamepadHotkeysValue: Map<String, Int>
        get() = decodeHotkeys(if (prefs.contains(KEY_GAMEPAD_HOTKEYS)) prefs.getString(KEY_GAMEPAD_HOTKEYS, "") else null)
    val gamepadHotkeys: Flow<Map<String, Int>> get() = observe(setOf(KEY_GAMEPAD_HOTKEYS)) { gamepadHotkeysValue }

    /** null clears the action's combination. */
    fun setGamepadHotkey(action: String, key: Int?) {
        if (action !in HOTKEY_ACTIONS) return
        val current = gamepadHotkeysValue.toMutableMap()
        if (key == null) {
            current.remove(action)
        } else {
            // One button per action: taking it from another action leaves that one unset.
            current.entries.removeAll { it.value == key && it.key != action }
            current[action] = key
        }
        prefs.edit { putString(KEY_GAMEPAD_HOTKEYS, encodeHotkeys(current)) }
    }

    // Game-menu edge handle and the quick-actions dock.
    val gameMenuEdgeHandleValue: Boolean get() = prefs.getBoolean(KEY_GAME_MENU_EDGE_HANDLE, true)
    val gameMenuHandleStyleValue: Int
        get() = prefs.getInt(KEY_GAME_MENU_HANDLE_STYLE, GAME_MENU_HANDLE_STYLE_PILL).coerceIn(0, GAME_MENU_HANDLE_STYLE_COUNT - 1)
    val gameMenuHandleSizeValue: Int
        get() = prefs.getInt(KEY_GAME_MENU_HANDLE_SIZE, DEFAULT_GAME_MENU_HANDLE_SIZE).coerceIn(MIN_GAME_MENU_HANDLE_SIZE, MAX_GAME_MENU_HANDLE_SIZE)
    val gameMenuHandleOpacityValue: Int
        get() = prefs.getInt(KEY_GAME_MENU_HANDLE_OPACITY, DEFAULT_GAME_MENU_HANDLE_OPACITY)
            .coerceIn(MIN_GAME_MENU_HANDLE_OPACITY, MAX_GAME_MENU_HANDLE_OPACITY)
    val gameMenuHandleLeftValue: Boolean get() = prefs.getBoolean(KEY_GAME_MENU_HANDLE_LEFT, false)
    val gameMenuHandlePositionValue: Float
        get() = prefs.getFloat(KEY_GAME_MENU_HANDLE_POSITION, DEFAULT_GAME_MENU_HANDLE_POSITION).takeIf { it.isFinite() }
            ?.coerceIn(0f, 1f) ?: DEFAULT_GAME_MENU_HANDLE_POSITION
    val gameMenuHandleGesturesValue: Int
        get() = prefs.getInt(KEY_GAME_MENU_HANDLE_GESTURES, GAME_MENU_HANDLE_GESTURES_TAP_DOCK)
            .coerceIn(GAME_MENU_HANDLE_GESTURES_TAP_DOCK, GAME_MENU_HANDLE_GESTURES_DOCK_ONLY)
    val quickDockActionsValue: List<QuickDockEntry>
        get() = QuickDockConfig.parse(prefs.getString(KEY_QUICK_DOCK_ACTIONS, null))

    val gameMenuHandleSettings: Flow<GameMenuHandleSettings>
        get() = observe(HANDLE_KEYS) {
            GameMenuHandleSettings(
                enabled = gameMenuEdgeHandleValue,
                style = gameMenuHandleStyleValue,
                sizePercent = gameMenuHandleSizeValue,
                opacityPercent = gameMenuHandleOpacityValue,
                left = gameMenuHandleLeftValue,
                position = gameMenuHandlePositionValue,
                gestures = gameMenuHandleGesturesValue,
                dock = quickDockActionsValue
            )
        }

    val currentGameMenuHandleSettings: GameMenuHandleSettings
        get() = GameMenuHandleSettings(
            enabled = gameMenuEdgeHandleValue,
            style = gameMenuHandleStyleValue,
            sizePercent = gameMenuHandleSizeValue,
            opacityPercent = gameMenuHandleOpacityValue,
            left = gameMenuHandleLeftValue,
            position = gameMenuHandlePositionValue,
            gestures = gameMenuHandleGesturesValue,
            dock = quickDockActionsValue
        )

    fun setGameMenuEdgeHandle(enabled: Boolean) = prefs.edit { putBoolean(KEY_GAME_MENU_EDGE_HANDLE, enabled) }
    fun setGameMenuHandleStyle(style: Int) = prefs.edit { putInt(KEY_GAME_MENU_HANDLE_STYLE, style.coerceIn(0, GAME_MENU_HANDLE_STYLE_COUNT - 1)) }
    fun setGameMenuHandleSize(size: Int) =
        prefs.edit { putInt(KEY_GAME_MENU_HANDLE_SIZE, size.coerceIn(MIN_GAME_MENU_HANDLE_SIZE, MAX_GAME_MENU_HANDLE_SIZE)) }
    fun setGameMenuHandleOpacity(opacity: Int) =
        prefs.edit { putInt(KEY_GAME_MENU_HANDLE_OPACITY, opacity.coerceIn(MIN_GAME_MENU_HANDLE_OPACITY, MAX_GAME_MENU_HANDLE_OPACITY)) }
    fun setGameMenuHandleLeft(left: Boolean) = prefs.edit { putBoolean(KEY_GAME_MENU_HANDLE_LEFT, left) }
    fun setGameMenuHandlePosition(position: Float) =
        prefs.edit { putFloat(KEY_GAME_MENU_HANDLE_POSITION, position.takeIf { it.isFinite() }?.coerceIn(0f, 1f) ?: DEFAULT_GAME_MENU_HANDLE_POSITION) }
    fun setGameMenuHandleGestures(mode: Int) =
        prefs.edit { putInt(KEY_GAME_MENU_HANDLE_GESTURES, mode.coerceIn(GAME_MENU_HANDLE_GESTURES_TAP_DOCK, GAME_MENU_HANDLE_GESTURES_DOCK_ONLY)) }
    fun setQuickDockActions(entries: List<QuickDockEntry>) =
        prefs.edit { putString(KEY_QUICK_DOCK_ACTIONS, QuickDockConfig.serialize(entries)) }

    // Game-menu animation and Store handle skin.
    /** Saved game-menu animation choice: a built-in key or `store:<id>` (see [GameMenuMotions]). */
    val gameMenuMotionChoiceValue: String get() = prefs.getString(KEY_GAME_MENU_MOTION, null) ?: GameMenuMotions.DEFAULT
    val gameMenuMotionChoice: Flow<String> get() = observe(MOTION_KEYS) { gameMenuMotionChoiceValue }
    /** The animation the game menu opens and closes with. A Store animation is read from the copy saved when it was applied. */
    val gameMenuMotionValue: GameMenuMotionSpec
        get() = GameMenuMotions.resolve(prefs.getString(KEY_GAME_MENU_MOTION, null), prefs.getString(KEY_GAME_MENU_MOTION_JSON, null))
    val gameMenuMotion: Flow<GameMenuMotionSpec> get() = observe(MOTION_KEYS) { gameMenuMotionValue }
    /** Installed Store handle skin drawn instead of the built-in handle style, or null. */
    val gameMenuHandleSkinValue: String? get() = prefs.getString(KEY_GAME_MENU_HANDLE_SKIN, null)?.takeIf(String::isNotBlank)
    val gameMenuHandleSkin: Flow<String?> get() = observe(setOf(KEY_GAME_MENU_HANDLE_SKIN)) { gameMenuHandleSkinValue }

    /** Selects a built-in game-menu animation; unknown keys fall back to the default. */
    fun setGameMenuMotionBuiltIn(key: String) = prefs.edit {
        putString(KEY_GAME_MENU_MOTION, key.takeIf(GameMenuMotions::isBuiltIn) ?: GameMenuMotions.DEFAULT)
        remove(KEY_GAME_MENU_MOTION_JSON)
    }
    /** Applies a Store animation; its description is saved too, so it keeps working from a backup. */
    fun setGameMenuMotionFromStore(id: String, spec: GameMenuMotionSpec) = prefs.edit {
        putString(KEY_GAME_MENU_MOTION, GameMenuMotions.STORE_PREFIX + id)
        putString(KEY_GAME_MENU_MOTION_JSON, GameMenuMotions.encode(spec))
    }
    /** Selects a Store handle skin, or null for the built-in style. */
    fun setGameMenuHandleSkin(id: String?) = prefs.edit {
        if (id.isNullOrBlank()) remove(KEY_GAME_MENU_HANDLE_SKIN) else putString(KEY_GAME_MENU_HANDLE_SKIN, id)
    }

    // Gamepad player order.
    val preferExternalGamepadPlayerOneValue: Boolean
        get() = prefs.getBoolean(KEY_PREFER_EXTERNAL_GAMEPAD_PLAYER_ONE, DEFAULT_PREFER_EXTERNAL_GAMEPAD_PLAYER_ONE)
    val preferExternalGamepadPlayerOne: Flow<Boolean>
        get() = observe(setOf(KEY_PREFER_EXTERNAL_GAMEPAD_PLAYER_ONE)) { preferExternalGamepadPlayerOneValue }
    fun setPreferExternalGamepadPlayerOne(enabled: Boolean) = prefs.edit { putBoolean(KEY_PREFER_EXTERNAL_GAMEPAD_PLAYER_ONE, enabled) }

    /** Every key the user set, for the settings backups (local file, Google Drive, cloud profiles). */
    fun exportJson(): JSONObject {
        val json = JSONObject()
        BACKUP_KEYS.forEach { key ->
            if (!prefs.contains(key)) return@forEach
            when (val value = prefs.all[key]) {
                is Boolean, is Int, is String -> json.put(key, value)
                is Float -> json.put(key, value.toDouble())
                else -> Unit
            }
        }
        prefs.getString(KEY_GAME_MENU_MOTION, null)?.let { json.put(KEY_GAME_MENU_MOTION, it) }
        prefs.getString(KEY_GAME_MENU_MOTION_JSON, null)?.let { json.put(KEY_GAME_MENU_MOTION_JSON, it) }
        gameMenuHandleSkinValue?.let { json.put(KEY_GAME_MENU_HANDLE_SKIN, it) }
        return json
    }

    /** Restores the keys a backup carries; unknown keys and wrong types are ignored, values re-clamped on read. */
    fun importJson(json: JSONObject) {
        prefs.edit {
            BACKUP_KEYS.forEach { key ->
                if (!json.has(key)) return@forEach
                when (key) {
                    in BOOLEAN_KEYS -> (json.opt(key) as? Boolean)?.let { putBoolean(key, it) }
                    in INT_KEYS -> (json.opt(key) as? Number)?.let { putInt(key, it.toInt()) }
                    in FLOAT_KEYS -> (json.opt(key) as? Number)?.toFloat()?.takeIf { it.isFinite() }?.let { putFloat(key, it) }
                    in STRING_KEYS -> (json.opt(key) as? String)?.let { putString(key, it.take(512)) }
                }
            }
            if (json.has(KEY_GAME_MENU_MOTION)) {
                val motion = json.optString(KEY_GAME_MENU_MOTION, GameMenuMotions.DEFAULT)
                val motionJson = (json.opt(KEY_GAME_MENU_MOTION_JSON) as? String)?.takeIf(String::isNotBlank)
                if (GameMenuMotions.storeId(motion) != null && GameMenuMotions.parse(motionJson) != null) {
                    putString(KEY_GAME_MENU_MOTION, motion)
                    putString(KEY_GAME_MENU_MOTION_JSON, motionJson)
                } else {
                    putString(KEY_GAME_MENU_MOTION, motion.takeIf(GameMenuMotions::isBuiltIn) ?: GameMenuMotions.DEFAULT)
                    remove(KEY_GAME_MENU_MOTION_JSON)
                }
            }
            if (json.has(KEY_GAME_MENU_HANDLE_SKIN)) {
                (json.opt(KEY_GAME_MENU_HANDLE_SKIN) as? String)?.takeIf { it.isNotBlank() && it.length <= 48 }
                    ?.let { putString(KEY_GAME_MENU_HANDLE_SKIN, it) } ?: remove(KEY_GAME_MENU_HANDLE_SKIN)
            }
        }
    }

    companion object {
        const val PREFS_NAME = "emucorev_control_prefs"

        const val DEFAULT_TOUCH_STICK_DEADZONE = 12
        const val MAX_TOUCH_STICK_DEADZONE = 40
        const val TOUCH_STICK_RESPONSE_LINEAR = 0
        const val TOUCH_STICK_RESPONSE_PRECISE = 1
        const val TOUCH_STICK_RESPONSE_FAST = 2
        const val MAX_OVERLAY_AUTO_DIM_SECONDS = 30
        const val DEFAULT_OVERLAY_AUTO_DIM_SECONDS = 5
        const val DEFAULT_OVERLAY_DIM_OPACITY = 30
        const val MIN_OVERLAY_DIM_OPACITY = 10

        const val GAME_MENU_HANDLE_STYLE_PILL = 0
        const val GAME_MENU_HANDLE_STYLE_GLASS = 1
        const val GAME_MENU_HANDLE_STYLE_NEON = 2
        const val GAME_MENU_HANDLE_STYLE_TAB = 3
        const val GAME_MENU_HANDLE_STYLE_DOTS = 4
        const val GAME_MENU_HANDLE_STYLE_COUNT = 5
        const val GAME_MENU_HANDLE_GESTURES_TAP_DOCK = 0
        const val GAME_MENU_HANDLE_GESTURES_PULL_DOCK = 1
        const val GAME_MENU_HANDLE_GESTURES_MENU_ONLY = 2
        const val GAME_MENU_HANDLE_GESTURES_DOCK_ONLY = 3
        const val DEFAULT_GAME_MENU_HANDLE_SIZE = 100
        const val MIN_GAME_MENU_HANDLE_SIZE = 60
        const val MAX_GAME_MENU_HANDLE_SIZE = 160
        const val DEFAULT_GAME_MENU_HANDLE_OPACITY = 45
        const val MIN_GAME_MENU_HANDLE_OPACITY = 15
        const val MAX_GAME_MENU_HANDLE_OPACITY = 100
        const val DEFAULT_GAME_MENU_HANDLE_POSITION = 0.28f

        const val DEFAULT_PREFER_EXTERNAL_GAMEPAD_PLAYER_ONE = true

        const val HOTKEY_QUICK_SAVE = "quick_save"
        const val HOTKEY_QUICK_LOAD = "quick_load"
        const val HOTKEY_PAUSE = "pause"
        const val HOTKEY_OPEN_MENU = "open_menu"
        const val HOTKEY_OPEN_GUIDE = "open_guide"
        /** Touches on the screen go to the rear panel, or back to the front one. */
        const val HOTKEY_REAR_TOUCH = "rear_touch"
        val HOTKEY_ACTIONS = listOf(HOTKEY_QUICK_SAVE, HOTKEY_QUICK_LOAD, HOTKEY_PAUSE, HOTKEY_OPEN_MENU, HOTKEY_OPEN_GUIDE, HOTKEY_REAR_TOUCH)
        val DEFAULT_HOTKEYS: Map<String, Int> = mapOf(
            HOTKEY_QUICK_SAVE to PadKeys.R1,
            HOTKEY_QUICK_LOAD to PadKeys.L1,
            HOTKEY_PAUSE to PadKeys.SQUARE,
            HOTKEY_OPEN_MENU to PadKeys.START,
            HOTKEY_OPEN_GUIDE to PadKeys.TRIANGLE,
            HOTKEY_REAR_TOUCH to PadKeys.DOWN
        )

        /** Buttons a hotkey can pair with Select: digital buttons the core gets as button bits. */
        val HOTKEY_PARTNERS: List<Int> = PadKeys.BUTTONS.filter { it in PadKeys.DIGITAL && it != PadKeys.SELECT }

        /** A hotkey on one button is stored as this plus the code of the button (GamepadBindingRules), which can be negative. */
        private const val HOTKEY_BUTTON_BASE = 0x100000

        /** The value of a hotkey that is one button; null when a hotkey cannot be put on it (a stick). */
        fun hotkeyButton(code: Int): Int? =
            if (GamepadBindingRules.isBindingCode(code) && !GamepadBindingRules.isStickCode(code)) HOTKEY_BUTTON_BASE + code else null

        /** The button of a hotkey that is one button; null for a pair with Select. */
        fun hotkeyButtonCode(value: Int): Int? = (value - HOTKEY_BUTTON_BASE).takeIf { value > HOTKEY_BUTTON_BASE / 2 && hotkeyButton(it) != null }

        internal fun decodeHotkeys(raw: String?): Map<String, Int> {
            if (raw == null) return DEFAULT_HOTKEYS
            return raw.split(',').mapNotNull { token ->
                val action = token.substringBefore(':', "").trim()
                val key = token.substringAfter(':', "").trim().toIntOrNull()
                if (action in HOTKEY_ACTIONS && key != null && (key in HOTKEY_PARTNERS || hotkeyButtonCode(key) != null)) action to key else null
            }.toMap()
        }

        internal fun encodeHotkeys(map: Map<String, Int>): String =
            map.filterKeys { it in HOTKEY_ACTIONS }.entries.joinToString(",") { "${it.key}:${it.value}" }

        private const val KEY_TOUCH_STICK_FLOATING_LEFT = "touch_stick_floating_left"
        private const val KEY_TOUCH_STICK_FLOATING_RIGHT = "touch_stick_floating_right"
        private const val KEY_TOUCH_STICK_DEADZONE = "touch_stick_deadzone"
        private const val KEY_TOUCH_STICK_RESPONSE = "touch_stick_response"
        private const val KEY_TOUCH_STICK_SNAP8 = "touch_stick_snap8"
        const val DEFAULT_TOUCH_THROUGH = true
        private const val KEY_TOUCH_THROUGH = "touch_through_buttons"
        private const val KEY_OVERLAY_AUTO_DIM_SECONDS = "overlay_auto_dim_seconds"
        private const val KEY_OVERLAY_DIM_OPACITY = "overlay_dim_opacity"
        private const val KEY_GAMEPAD_HOTKEYS_ENABLED = "gamepad_hotkeys_enabled"
        private const val KEY_GAMEPAD_HOTKEYS = "gamepad_hotkeys"
        private const val KEY_GAME_MENU_EDGE_HANDLE = "game_menu_edge_handle"
        private const val KEY_GAME_MENU_HANDLE_STYLE = "game_menu_handle_style"
        private const val KEY_GAME_MENU_HANDLE_SIZE = "game_menu_handle_size"
        private const val KEY_GAME_MENU_HANDLE_OPACITY = "game_menu_handle_opacity"
        private const val KEY_GAME_MENU_HANDLE_LEFT = "game_menu_handle_left"
        private const val KEY_GAME_MENU_HANDLE_POSITION = "game_menu_handle_position"
        private const val KEY_GAME_MENU_HANDLE_GESTURES = "game_menu_handle_gestures"
        private const val KEY_QUICK_DOCK_ACTIONS = "quick_dock_actions"
        private const val KEY_GAME_MENU_MOTION = "game_menu_motion"
        private const val KEY_GAME_MENU_MOTION_JSON = "game_menu_motion_json"
        private const val KEY_GAME_MENU_HANDLE_SKIN = "game_menu_handle_skin"
        private const val KEY_PREFER_EXTERNAL_GAMEPAD_PLAYER_ONE = "prefer_external_gamepad_player_one"

        private val FEEL_KEYS = setOf(
            KEY_TOUCH_STICK_FLOATING_LEFT, KEY_TOUCH_STICK_FLOATING_RIGHT, KEY_TOUCH_STICK_DEADZONE,
            KEY_TOUCH_STICK_RESPONSE, KEY_TOUCH_STICK_SNAP8, KEY_OVERLAY_AUTO_DIM_SECONDS, KEY_OVERLAY_DIM_OPACITY
        )
        private val HANDLE_KEYS = setOf(
            KEY_GAME_MENU_EDGE_HANDLE, KEY_GAME_MENU_HANDLE_STYLE, KEY_GAME_MENU_HANDLE_SIZE, KEY_GAME_MENU_HANDLE_OPACITY,
            KEY_GAME_MENU_HANDLE_LEFT, KEY_GAME_MENU_HANDLE_POSITION, KEY_GAME_MENU_HANDLE_GESTURES, KEY_QUICK_DOCK_ACTIONS
        )
        private val MOTION_KEYS = setOf(KEY_GAME_MENU_MOTION, KEY_GAME_MENU_MOTION_JSON)
        private val BOOLEAN_KEYS = setOf(
            KEY_TOUCH_STICK_FLOATING_LEFT, KEY_TOUCH_STICK_FLOATING_RIGHT, KEY_TOUCH_STICK_SNAP8,
            KEY_GAMEPAD_HOTKEYS_ENABLED, KEY_GAME_MENU_EDGE_HANDLE, KEY_GAME_MENU_HANDLE_LEFT,
            KEY_PREFER_EXTERNAL_GAMEPAD_PLAYER_ONE, KEY_TOUCH_THROUGH
        )
        private val INT_KEYS = setOf(
            KEY_TOUCH_STICK_DEADZONE, KEY_TOUCH_STICK_RESPONSE, KEY_OVERLAY_AUTO_DIM_SECONDS, KEY_OVERLAY_DIM_OPACITY,
            KEY_GAME_MENU_HANDLE_STYLE, KEY_GAME_MENU_HANDLE_SIZE, KEY_GAME_MENU_HANDLE_OPACITY, KEY_GAME_MENU_HANDLE_GESTURES
        )
        private val FLOAT_KEYS = setOf(KEY_GAME_MENU_HANDLE_POSITION)
        private val STRING_KEYS = setOf(KEY_GAMEPAD_HOTKEYS, KEY_QUICK_DOCK_ACTIONS)

        /** Keys carried by every settings backup. */
        val BACKUP_KEYS: Set<String> = BOOLEAN_KEYS + INT_KEYS + FLOAT_KEYS + STRING_KEYS
    }
}

/** Everything the game screen needs to draw the edge handle and its dock. */
data class GameMenuHandleSettings(
    val enabled: Boolean = true,
    val style: Int = ControlPreferences.GAME_MENU_HANDLE_STYLE_PILL,
    val sizePercent: Int = ControlPreferences.DEFAULT_GAME_MENU_HANDLE_SIZE,
    val opacityPercent: Int = ControlPreferences.DEFAULT_GAME_MENU_HANDLE_OPACITY,
    val left: Boolean = false,
    val position: Float = ControlPreferences.DEFAULT_GAME_MENU_HANDLE_POSITION,
    val gestures: Int = ControlPreferences.GAME_MENU_HANDLE_GESTURES_TAP_DOCK,
    val dock: List<QuickDockEntry> = QuickDockConfig.DEFAULT
)
