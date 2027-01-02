// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

import android.content.Context
import com.sbro.emucorev.core.AtomicTextFile
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import kotlinx.serialization.Serializable
import kotlinx.serialization.json.Json
import org.json.JSONObject
import java.io.File

/**
 * What the game sees for each pad input, on top of every input device (touch overlay, gamepad).
 * Keys are [PadKeys]; the model is EmuCoreX's InputRemapProfile with the Vita's buttons.
 */
@Serializable
data class InputRemapProfile(
    /** Swap Cross and Circle (Japanese confirm/cancel layout). */
    val swapConfirm: Boolean = false,
    /** L1 <-> L2 and R1 <-> R2 (L2/R2 exist on PS TV pads and the overlay's optional triggers). */
    val swapShoulders: Boolean = false,
    /** Left stick <-> right stick, including L3 <-> R3. */
    val swapSticks: Boolean = false,
    /** D-pad drives the left stick (full tilt) instead of the D-pad. */
    val dpadAsLeftStick: Boolean = false,
    /** Left stick drives the D-pad (8 directions) instead of the stick. */
    val leftStickAsDpad: Boolean = false,
    /** Explicit per-button remaps, applied after the swaps: source key -> target key, [PadKeys.NONE] disables. */
    val buttonRemap: Map<Int, Int> = emptyMap(),
    /** Game buttons that auto-fire while held. */
    val turboKeys: Set<Int> = emptySet(),
    val turboRateHz: Int = DEFAULT_TURBO_RATE_HZ,
    /** Game buttons that latch: one press holds, the next releases. */
    val toggleKeys: Set<Int> = emptySet(),
    /** Left stick tilt while the walk modifier is held, in percent. */
    val walkPercent: Int = DEFAULT_WALK_PERCENT,
    /** Analog L2/R2 below this travel count as released. */
    val triggerDeadzonePercent: Int = 0,
    /** Analog L2/R2 past the dead zone report full press. */
    val digitalTriggers: Boolean = false
) {
    val isDefault: Boolean get() = this == InputRemapProfile()

    fun sanitized(): InputRemapProfile = copy(
        buttonRemap = buttonRemap.filter { (from, to) -> from in PadKeys.REMAPPABLE && (to in PadKeys.REMAPPABLE || to == PadKeys.NONE) && from != to },
        turboKeys = turboKeys.filterTo(LinkedHashSet()) { it in PadKeys.TURBO_CAPABLE },
        toggleKeys = toggleKeys.filterTo(LinkedHashSet()) { it in PadKeys.TURBO_CAPABLE },
        turboRateHz = turboRateHz.coerceIn(MIN_TURBO_RATE_HZ, MAX_TURBO_RATE_HZ),
        walkPercent = walkPercent.coerceIn(MIN_WALK_PERCENT, 100),
        triggerDeadzonePercent = triggerDeadzonePercent.coerceIn(0, MAX_TRIGGER_DEADZONE_PERCENT)
    )

    companion object {
        const val DEFAULT_TURBO_RATE_HZ = 12
        const val MIN_TURBO_RATE_HZ = 4
        const val MAX_TURBO_RATE_HZ = 30
        const val DEFAULT_WALK_PERCENT = 50
        const val MIN_WALK_PERCENT = 10
        const val MAX_TRIGGER_DEADZONE_PERCENT = 80
    }
}

/**
 * Pad keys of the remapper. Buttons use the core's button numbers (hostio.h, the same numbers the
 * overlay and HostGamepads send), so a remapped button goes to the core unchanged; triggers and
 * stick directions get their own codes because the core receives them as axes.
 */
object PadKeys {
    const val NONE = -1
    const val CROSS = 0
    const val CIRCLE = 1
    const val SQUARE = 2
    const val TRIANGLE = 3
    const val SELECT = 4
    const val START = 6
    const val L3 = 7
    const val R3 = 8
    const val L1 = 9
    const val R1 = 10
    const val UP = 11
    const val DOWN = 12
    const val LEFT = 13
    const val RIGHT = 14
    const val L2 = 20
    const val R2 = 21
    const val LEFT_STICK_UP = 30
    const val LEFT_STICK_RIGHT = 31
    const val LEFT_STICK_DOWN = 32
    const val LEFT_STICK_LEFT = 33
    const val RIGHT_STICK_UP = 34
    const val RIGHT_STICK_RIGHT = 35
    const val RIGHT_STICK_DOWN = 36
    const val RIGHT_STICK_LEFT = 37

    /** Virtual: while held, the left stick tilt is scaled to [InputRemapProfile.walkPercent]. Never reaches the core. */
    const val WALK = 40

    val DPAD = listOf(UP, RIGHT, DOWN, LEFT)
    val LEFT_STICK = listOf(LEFT_STICK_UP, LEFT_STICK_RIGHT, LEFT_STICK_DOWN, LEFT_STICK_LEFT)
    val RIGHT_STICK = listOf(RIGHT_STICK_UP, RIGHT_STICK_RIGHT, RIGHT_STICK_DOWN, RIGHT_STICK_LEFT)
    val STICK_DIRECTIONS: Set<Int> = (LEFT_STICK + RIGHT_STICK).toSet()
    val TRIGGERS: Set<Int> = setOf(L2, R2)

    /** Digital buttons the core takes as button bits (everything but triggers and stick directions). */
    val DIGITAL: Set<Int> = setOf(CROSS, CIRCLE, SQUARE, TRIANGLE, SELECT, START, L3, R3, L1, R1, UP, DOWN, LEFT, RIGHT)

    /** Buttons offered in the remap table, in pad order. */
    val BUTTONS = listOf(CROSS, CIRCLE, SQUARE, TRIANGLE, L1, R1, L2, R2, L3, R3, START, SELECT, UP, DOWN, LEFT, RIGHT)
    val REMAPPABLE: Set<Int> = (BUTTONS + LEFT_STICK + RIGHT_STICK).toSet()
    val TURBO_CAPABLE: Set<Int> = setOf(CROSS, CIRCLE, SQUARE, TRIANGLE, L1, R1, L2, R2, L3, R3, UP, DOWN, LEFT, RIGHT)

    fun label(key: Int): String = when (key) {
        CROSS -> "✕"
        CIRCLE -> "○"
        SQUARE -> "□"
        TRIANGLE -> "△"
        L1 -> "L1"
        R1 -> "R1"
        L2 -> "L2"
        R2 -> "R2"
        L3 -> "L3"
        R3 -> "R3"
        START -> "Start"
        SELECT -> "Select"
        UP -> "↑"
        DOWN -> "↓"
        LEFT -> "←"
        RIGHT -> "→"
        LEFT_STICK_UP -> "L↑"
        LEFT_STICK_DOWN -> "L↓"
        LEFT_STICK_LEFT -> "L←"
        LEFT_STICK_RIGHT -> "L→"
        RIGHT_STICK_UP -> "R↑"
        RIGHT_STICK_DOWN -> "R↓"
        RIGHT_STICK_LEFT -> "R←"
        RIGHT_STICK_RIGHT -> "R→"
        else -> "—"
    }
}

/** A game's own on-screen stick feel and idle dimming (Game manager → Controls). */
@Serializable
data class ControlFeelOverride(
    val floatingLeft: Boolean = false,
    val floatingRight: Boolean = false,
    val deadzonePercent: Int = ControlPreferences.DEFAULT_TOUCH_STICK_DEADZONE,
    val response: Int = ControlPreferences.TOUCH_STICK_RESPONSE_LINEAR,
    val snap8: Boolean = false,
    val autoDimSeconds: Int = ControlPreferences.DEFAULT_OVERLAY_AUTO_DIM_SECONDS,
    val dimOpacity: Int = ControlPreferences.DEFAULT_OVERLAY_DIM_OPACITY
) {
    fun sanitized() = copy(
        deadzonePercent = deadzonePercent.coerceIn(0, ControlPreferences.MAX_TOUCH_STICK_DEADZONE),
        response = response.coerceIn(ControlPreferences.TOUCH_STICK_RESPONSE_LINEAR, ControlPreferences.TOUCH_STICK_RESPONSE_FAST),
        autoDimSeconds = autoDimSeconds.coerceIn(0, ControlPreferences.MAX_OVERLAY_AUTO_DIM_SECONDS),
        dimOpacity = dimOpacity.coerceIn(ControlPreferences.MIN_OVERLAY_DIM_OPACITY, 90)
    )
}

/** The global remap profile plus per-game overrides, stored in one small JSON file. */
@Serializable
data class InputRemapStore(
    val global: InputRemapProfile = InputRemapProfile(),
    /** Per-game profiles keyed by title id; absent = the game follows [global]. */
    val games: Map<String, InputRemapProfile> = emptyMap(),
    /** Per-game on-screen stick feel / idle dimming; absent = the game follows the app settings. */
    val feel: Map<String, ControlFeelOverride> = emptyMap(),
    /** Per game: do touches on the on-screen buttons reach its touch screen; absent = as in the app settings. */
    val touchThrough: Map<String, Boolean> = emptyMap()
) {
    fun forGame(gameKey: String?): InputRemapProfile = gameKey?.let(games::get) ?: global
}

class InputRemapRepository(context: Context) {
    private val file = File(context.applicationContext.filesDir, FILE_NAME)

    fun read(): InputRemapStore = runCatching {
        if (!file.isFile) return InputRemapStore()
        decode(file.readText())
    }.getOrDefault(InputRemapStore())

    /** The whole store (global and per-game remaps, per-game stick feel) for settings backups. */
    fun exportJson(): JSONObject = JSONObject(JSON.encodeToString(InputRemapStore.serializer(), read()))

    /** Replaces the store with one from a backup; invalid entries are dropped, not trusted. */
    suspend fun importJson(json: JSONObject) {
        val incoming = decode(json.toString())
        update { incoming }
    }

    /** Blocking variant of [importJson] for restore paths that are not suspending. */
    fun importJsonBlocking(json: JSONObject) {
        val incoming = decode(json.toString())
        synchronized(BLOCKING_LOCK) { write(incoming) }
    }

    suspend fun update(transform: (InputRemapStore) -> InputRemapStore): InputRemapStore = withContext(Dispatchers.IO) {
        LOCK.withLock {
            synchronized(BLOCKING_LOCK) {
                val next = transform(read())
                write(next)
                next
            }
        }
    }

    private fun write(next: InputRemapStore) {
        file.parentFile?.mkdirs()
        AtomicTextFile.write(file, JSON.encodeToString(InputRemapStore.serializer(), next))
        com.sbro.emucorev.core.InputRemapper.setProfile(next.forGame(activeGameKey))
        mutableActiveFeel.value = activeGameKey?.let(next.feel::get)
        mutableActiveTouchThrough.value = activeGameKey?.let(next.touchThrough::get)
    }

    /** Call when a game starts (its title id) or stops (null); applies the matching profile. */
    suspend fun activateGame(gameKey: String?) = withContext(Dispatchers.IO) {
        activeGameKey = gameKey?.takeIf { it.isNotBlank() }
        val store = read()
        com.sbro.emucorev.core.InputRemapper.setProfile(store.forGame(activeGameKey))
        mutableActiveFeel.value = activeGameKey?.let(store.feel::get)
        mutableActiveTouchThrough.value = activeGameKey?.let(store.touchThrough::get)
    }

    /** null: the game follows the app settings. */
    suspend fun setGameTouchThrough(gameKey: String, enabled: Boolean?) = update { store ->
        store.copy(touchThrough = if (enabled == null) store.touchThrough - gameKey else store.touchThrough + (gameKey to enabled))
    }

    /** null removes the game's own stick feel so it follows the app settings again. */
    suspend fun setGameFeel(gameKey: String, feel: ControlFeelOverride?) = update { store ->
        store.copy(feel = if (feel == null) store.feel - gameKey else store.feel + (gameKey to feel.sanitized()))
    }

    /** The game has nothing of its own any more: remapped buttons, feel of the sticks, touches through the buttons. */
    suspend fun followGlobal(gameKey: String) = update { store ->
        store.copy(games = store.games - gameKey, feel = store.feel - gameKey, touchThrough = store.touchThrough - gameKey)
    }

    suspend fun setGlobal(profile: InputRemapProfile) = update { it.copy(global = profile.sanitized()) }

    /** null removes the game's own profile so it follows the global one again. */
    suspend fun setGame(gameKey: String, profile: InputRemapProfile?) = update { store ->
        store.copy(games = if (profile == null) store.games - gameKey else store.games + (gameKey to profile.sanitized()))
    }

    companion object {
        const val FILE_NAME = "input-remap.json"
        private const val MAX_GAME_PROFILES = 2000
        private val LOCK = Mutex()
        private val BLOCKING_LOCK = Any()

        @Volatile
        private var activeGameKey: String? = null
        private val mutableActiveFeel = MutableStateFlow<ControlFeelOverride?>(null)

        /** The running game's own stick feel, or null when it follows the app settings. */
        val activeFeel: StateFlow<ControlFeelOverride?> = mutableActiveFeel
        private val mutableActiveTouchThrough = MutableStateFlow<Boolean?>(null)

        /** The running game's own choice, or null when it follows the app settings. */
        val activeTouchThrough: StateFlow<Boolean?> = mutableActiveTouchThrough

        /** The game screen closed: no game profile applies any more. */
        fun deactivate() {
            activeGameKey = null
            mutableActiveFeel.value = null
            mutableActiveTouchThrough.value = null
            com.sbro.emucorev.core.InputRemapper.setProfile(InputRemapProfile())
        }
        private val JSON = Json { ignoreUnknownKeys = true; encodeDefaults = false }

        internal fun decode(raw: String): InputRemapStore =
            JSON.decodeFromString(InputRemapStore.serializer(), raw).sanitizedStore()

        internal fun encode(store: InputRemapStore): String = JSON.encodeToString(InputRemapStore.serializer(), store)

        private fun InputRemapStore.sanitizedStore(): InputRemapStore = copy(
            global = global.sanitized(),
            games = games.mapValues { it.value.sanitized() }.filterKeys { it.isNotBlank() }.entries
                .take(MAX_GAME_PROFILES).associate { it.key to it.value },
            feel = feel.mapValues { it.value.sanitized() }.filterKeys { it.isNotBlank() }.entries
                .take(MAX_GAME_PROFILES).associate { it.key to it.value },
            touchThrough = touchThrough.filterKeys { it.isNotBlank() }.entries.take(MAX_GAME_PROFILES).associate { it.key to it.value }
        )
    }
}
