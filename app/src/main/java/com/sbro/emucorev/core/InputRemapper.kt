// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import com.sbro.emucorev.data.InputRemapProfile
import com.sbro.emucorev.data.PadKeys
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlin.math.max

/**
 * Sits between every local input source (touch overlay, each gamepad) and the core: rewrites which
 * pad key a press reaches (swaps, remap table, D-pad <-> stick), then applies toggle, turbo, the walk
 * modifier and the trigger dead zone. Ported from EmuCoreX's InputRemapper; EmuCoreV's sources hand
 * over whole pad states (buttons, sticks, triggers), so the remapper maps states instead of events.
 *
 * Each source is a channel with its own latch state, so a touch press and a gamepad press of the
 * same button never release each other. Several inputs mapped onto the same game button hold it
 * until the last of them is released.
 */
object InputRemapper {

    /** One source's pad: digital [PadKeys] buttons, sticks in -1..1 (y down), triggers in 0..1. */
    data class PadState(
        val buttons: Set<Int> = emptySet(),
        val leftX: Float = 0f,
        val leftY: Float = 0f,
        val rightX: Float = 0f,
        val rightY: Float = 0f,
        val l2: Float = 0f,
        val r2: Float = 0f,
        /** The virtual walk modifier is held (touch only; never reaches the core). */
        val walk: Boolean = false
    ) {
        companion object {
            val NEUTRAL = PadState()
        }
    }

    const val CHANNEL_TOUCH = -1

    private class ChannelState(var refresh: () -> Unit) {
        val latched = HashSet<Int>()
        var togglePressed: Set<Int> = emptySet()
        var turboHeld = false
    }

    private val lock = Any()
    private val channels = HashMap<Int, ChannelState>()
    private val turboScope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private var turboJob: Job? = null

    @Volatile
    private var turboPhase = true

    @Volatile
    private var profile = InputRemapProfile()

    @Volatile
    private var keyMap: Map<Int, Int> = emptyMap()

    val activeProfile: InputRemapProfile get() = profile

    fun setProfile(next: InputRemapProfile) {
        val sanitized = next.sanitized()
        if (sanitized == profile) return
        val refreshes = synchronized(lock) {
            profile = sanitized
            keyMap = buildKeyMap(sanitized)
            channels.values.forEach {
                it.latched.clear()
                it.togglePressed = emptySet()
                it.turboHeld = false
            }
            updateTurboLocked()
            channels.values.map { it.refresh }
        }
        // A changed mapping must not strand a held target: every source sends its state again.
        refreshes.forEach { val _ = runCatching(it) }
    }

    /** Forgets a source (gamepad gone, overlay detached), with its latched buttons. */
    fun release(channel: Int) {
        synchronized(lock) {
            channels.remove(channel)
            updateTurboLocked()
        }
    }

    /**
     * Returns what the game sees for [raw] from [channel]. [refresh] is called when the output changes
     * without new input (turbo phase, profile change); it must submit the source's current state again.
     */
    fun map(channel: Int, raw: PadState, refresh: () -> Unit): PadState {
        val current = profile
        synchronized(lock) {
            val state = channels.getOrPut(channel) { ChannelState(refresh) }
            state.refresh = refresh
            if (current.isDefault && !raw.walk) {
                if (state.turboHeld || state.latched.isNotEmpty()) {
                    state.turboHeld = false
                    state.latched.clear()
                    updateTurboLocked()
                }
                return raw
            }
            val out = mapLocked(current, keyMap, raw, state, turboPhase)
            updateTurboLocked()
            return out
        }
    }

    private fun mapLocked(p: InputRemapProfile, map: Map<Int, Int>, raw: PadState, state: ChannelState, phase: Boolean): PadState {
        val merged = HashMap<Int, Float>()
        fun feed(key: Int, value: Float) {
            if (value <= 0f) return
            val shaped = if (key in PadKeys.TRIGGERS) shapeTrigger(value, p) else value
            if (shaped <= 0f) return
            val target = map[key] ?: key
            if (target == PadKeys.NONE) return
            val converted = convert(key, target, shaped)
            if (converted > 0f) merged[target] = max(merged[target] ?: 0f, converted)
        }
        raw.buttons.forEach { feed(it, 1f) }
        feed(PadKeys.L2, raw.l2)
        feed(PadKeys.R2, raw.r2)
        feed(PadKeys.LEFT_STICK_RIGHT, raw.leftX)
        feed(PadKeys.LEFT_STICK_LEFT, -raw.leftX)
        feed(PadKeys.LEFT_STICK_DOWN, raw.leftY)
        feed(PadKeys.LEFT_STICK_UP, -raw.leftY)
        feed(PadKeys.RIGHT_STICK_RIGHT, raw.rightX)
        feed(PadKeys.RIGHT_STICK_LEFT, -raw.rightX)
        feed(PadKeys.RIGHT_STICK_DOWN, raw.rightY)
        feed(PadKeys.RIGHT_STICK_UP, -raw.rightY)

        // Toggle: edges are taken after conversion, so a small stick movement never flips a latch.
        val togglePressedNow = HashSet<Int>()
        p.toggleKeys.forEach { key ->
            if (key in PadKeys.STICK_DIRECTIONS) return@forEach
            if ((merged[key] ?: 0f) >= PRESS_THRESHOLD) togglePressedNow += key
        }
        togglePressedNow.forEach { key ->
            if (key !in state.togglePressed && !state.latched.add(key)) state.latched.remove(key)
        }
        state.togglePressed = togglePressedNow
        p.toggleKeys.forEach { key ->
            if (key in PadKeys.STICK_DIRECTIONS) return@forEach
            if (key in state.latched) merged[key] = 1f else merged.remove(key)
        }

        if (raw.walk) {
            val scale = p.walkPercent / 100f
            PadKeys.LEFT_STICK.forEach { key -> merged[key]?.let { merged[key] = it * scale } }
        }

        state.turboHeld = p.turboKeys.any { (merged[it] ?: 0f) > 0f }
        if (!phase) p.turboKeys.forEach { merged.remove(it) }

        val buttons = merged.filter { (key, value) -> key in PadKeys.DIGITAL && value >= PRESS_THRESHOLD }.keys
        fun axis(positive: Int, negative: Int) = ((merged[positive] ?: 0f) - (merged[negative] ?: 0f)).coerceIn(-1f, 1f)
        return PadState(
            buttons = buttons,
            leftX = axis(PadKeys.LEFT_STICK_RIGHT, PadKeys.LEFT_STICK_LEFT),
            leftY = axis(PadKeys.LEFT_STICK_DOWN, PadKeys.LEFT_STICK_UP),
            rightX = axis(PadKeys.RIGHT_STICK_RIGHT, PadKeys.RIGHT_STICK_LEFT),
            rightY = axis(PadKeys.RIGHT_STICK_DOWN, PadKeys.RIGHT_STICK_UP),
            l2 = (merged[PadKeys.L2] ?: 0f).coerceIn(0f, 1f),
            r2 = (merged[PadKeys.R2] ?: 0f).coerceIn(0f, 1f)
        )
    }

    private fun shapeTrigger(value: Float, p: InputRemapProfile): Float {
        val threshold = p.triggerDeadzonePercent / 100f
        if (value <= threshold) return 0f
        if (p.digitalTriggers) return 1f
        if (threshold <= 0f) return value
        return ((value - threshold) / (1f - threshold)).coerceIn(0.004f, 1f)
    }

    /** Converts a value between digital buttons, triggers and analog stick directions. */
    private fun convert(from: Int, to: Int, value: Float): Float {
        val fromStick = from in PadKeys.STICK_DIRECTIONS
        val toDigital = to in PadKeys.DIGITAL
        return when {
            // Half tilt is the conventional digital threshold for a stick mapped onto a button.
            fromStick && toDigital -> if (value >= PRESS_THRESHOLD) 1f else 0f
            from in PadKeys.TRIGGERS && toDigital -> 1f
            else -> value
        }
    }

    private fun updateTurboLocked() {
        val needed = profile.turboKeys.isNotEmpty() && channels.values.any { it.turboHeld }
        if (needed && turboJob?.isActive != true) {
            turboJob = turboScope.launch { runTurbo() }
        } else if (!needed && turboJob != null) {
            turboJob?.cancel()
            turboJob = null
            turboPhase = true
        }
    }

    private suspend fun runTurbo() {
        while (kotlin.coroutines.coroutineContext.isActive) {
            val halfPeriod = (500L / profile.turboRateHz.coerceAtLeast(1)).coerceAtLeast(8L)
            delay(halfPeriod)
            val refreshes = synchronized(lock) {
                turboPhase = !turboPhase
                channels.values.filter { it.turboHeld }.map { it.refresh }
            }
            refreshes.forEach { val _ = runCatching(it) }
        }
    }

    internal fun buildKeyMap(p: InputRemapProfile): Map<Int, Int> {
        val map = HashMap<Int, Int>()
        fun swap(a: Int, b: Int) {
            val ta = map[a] ?: a
            val tb = map[b] ?: b
            map[a] = tb
            map[b] = ta
        }
        if (p.swapConfirm) swap(PadKeys.CROSS, PadKeys.CIRCLE)
        if (p.swapShoulders) {
            swap(PadKeys.L1, PadKeys.L2)
            swap(PadKeys.R1, PadKeys.R2)
        }
        if (p.swapSticks) {
            PadKeys.LEFT_STICK.zip(PadKeys.RIGHT_STICK).forEach { (l, r) -> swap(l, r) }
            swap(PadKeys.L3, PadKeys.R3)
        }
        // Both conversions name the physical control: the D-pad drives the game's left stick, and the
        // physical left stick drives the D-pad even when the sticks are swapped.
        if (p.dpadAsLeftStick) PadKeys.DPAD.zip(PadKeys.LEFT_STICK).forEach { (d, s) -> map[d] = s }
        if (p.leftStickAsDpad) PadKeys.LEFT_STICK.zip(PadKeys.DPAD).forEach { (s, d) -> map[s] = d }
        map.putAll(p.buttonRemap)
        return map.filter { (k, v) -> k != v }
    }

    /** For tests: drops every channel and returns to the default profile. */
    internal fun resetForTest() {
        synchronized(lock) {
            channels.clear()
            profile = InputRemapProfile()
            keyMap = emptyMap()
            turboJob?.cancel()
            turboJob = null
            turboPhase = true
        }
    }

    /** For tests: flips the turbo phase as the turbo clock would. */
    internal fun setTurboPhaseForTest(phase: Boolean) {
        turboPhase = phase
    }

    private const val PRESS_THRESHOLD = 0.5f
}
