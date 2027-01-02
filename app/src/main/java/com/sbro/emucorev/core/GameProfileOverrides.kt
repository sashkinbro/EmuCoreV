// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.launch
import java.lang.reflect.Field
import java.lang.reflect.Modifier

/**
 * A per-game profile stores the effective config plus the names of the fields the user really changed
 * (`user-overrides`). Only those fields are applied over the global settings, here and in the native core
 * (config/profile_overrides.h holds the shared name table); every other field keeps following the global settings.
 */
internal object ConfigOverrides {
    /** Driver choice has its own override mode in the profile. */
    private val excluded = setOf("customDriverName")

    /**
     * What a legacy profile (written before `user-overrides` existed) still pins: the app's own input-mapping fields
     * (the native core's legacy_pinned holds no renderer any more). Everything else follows the global settings.
     * touchHaptics is not among them: what is on there is a copy of the old default, which is off now.
     */
    val LEGACY_PINNED: Set<String> = setOf(
        "enableGamepadOverlay", "overlayShowTouchSwitch", "overlayScale", "overlayOpacity",
        "touchHapticsPreset", "touchHapticsStrength",
        "gyroMode", "gyroSensitivity", "gyroSmoothing", "gyroInvertX", "gyroInvertY",
        "analogMultiplier", "gamepadDeadzone", "gamepadTriggerThreshold", "gamepadButtonProfile",
        "gamepadVibration", "gamepadVibrationStrength", "deviceVibrationFallback", "gamepadSwapSticks",
        "gamepadInvertLeftX", "gamepadInvertLeftY", "gamepadInvertRightX", "gamepadInvertRightY"
    )

    /** Names that older profiles hold for fields that are called differently now. */
    private val renamed = mapOf("stretchDisplayArea" to "aspectRatio")

    private val fields: List<Field> by lazy {
        VitaCoreConfig::class.java.declaredFields
            .filter { !Modifier.isStatic(it.modifiers) && !it.isSynthetic }
            .onEach { it.isAccessible = true }
    }

    fun changed(before: VitaCoreConfig, after: VitaCoreConfig): Set<String> =
        fields.filter { it.name !in excluded && it.get(before) != it.get(after) }.mapTo(linkedSetOf()) { it.name }

    /** [base] with the listed fields taken from [stored]. */
    fun merge(base: VitaCoreConfig, stored: VitaCoreConfig, names: Set<String>): VitaCoreConfig {
        val result = base.copy()
        fields.forEach { if (it.name in names && it.name !in excluded) it.set(result, it.get(stored)) }
        return result
    }

    /**
     * The fields that are the game's own after an edit: a field the user set back to what the general settings give
     * ([general]) follows them again, as in EmuCoreX. Fields nobody touched stay as they were. Frame generation has a
     * choice "Auto" of its own, so there even the same value is a choice.
     */
    fun ownAfter(existing: Set<String>, changed: Set<String>, config: VitaCoreConfig, general: VitaCoreConfig): Set<String> {
        val back = changed - changed(general, config) - VitaCoreConfig::frameGeneration.name
        return existing + changed - back
    }

    fun encode(names: Set<String>): String = names.sorted().joinToString(",")

    fun decode(raw: String): Set<String> {
        val known = fields.mapTo(hashSetOf()) { it.name }
        return raw.split(',').map { it.trim() }.map { renamed[it] ?: it }.filter { it in known }.toSet()
    }
}

/**
 * Coalesces menu changes into background writes: the newest config wins, changed field names accumulate,
 * and one write runs at a time. Callers never block.
 */
class ProfileWriteQueue(
    private val scope: CoroutineScope,
    private val dispatcher: CoroutineDispatcher,
    private val write: (config: VitaCoreConfig, changed: Set<String>, released: Set<String>) -> Unit
) {
    private val lock = Any()
    private var pendingConfig: VitaCoreConfig? = null
    private var pendingFields = linkedSetOf<String>()
    private var pendingReleased = linkedSetOf<String>()
    private var running = false

    /** [released]: fields that follow the global settings from now on ([config] already has the global values). */
    fun submit(config: VitaCoreConfig, changed: Set<String>, released: Set<String> = emptySet()) {
        if (changed.isEmpty() && released.isEmpty()) return
        synchronized(lock) {
            pendingConfig = config
            pendingFields.removeAll(released)
            pendingReleased.addAll(released)
            pendingReleased.removeAll(changed)
            pendingFields.addAll(changed)
            if (running) return
            running = true
        }
        scope.launch(dispatcher) { drain() }
    }

    private fun drain() {
        while (true) {
            val config: VitaCoreConfig
            val fields: Set<String>
            val released: Set<String>
            synchronized(lock) {
                config = pendingConfig ?: run { running = false; return }
                fields = pendingFields
                released = pendingReleased
                pendingConfig = null
                pendingFields = linkedSetOf()
                pendingReleased = linkedSetOf()
            }
            val _ = runCatching { write(config, fields, released) }
        }
    }
}
