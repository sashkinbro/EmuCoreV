// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

import kotlinx.serialization.Serializable
import kotlinx.serialization.json.Json

/**
 * How the in-game menu opens and closes. Built-in presets and Store `.ecxmotion` packages share this
 * one description, so a downloaded animation can only combine the same safe primitives: a slide from
 * an edge, a fade and a scale, timed by a tween or a spring.
 */
@Serializable
data class GameMenuMotionPart(
    /** Edge the menu slides in from (or out to): side (the menu's own edge), opposite, top, bottom or none. */
    val from: String = FROM_SIDE,
    /** Slide distance as a fraction of the menu's size, 0..1. */
    val distance: Float = 1f,
    val fade: Boolean = true,
    /** Scale the menu starts at (enter) or ends at (exit); 1 = no scaling. */
    val scale: Float = 1f,
    /** 0 = instant. */
    val durationMs: Int = 170,
    /** standard, decelerate, accelerate, linear or spring. */
    val easing: String = EASING_STANDARD,
    /** Spring only: 0 = no overshoot, up to 0.8 = very bouncy. */
    val bounce: Float = 0f
) {
    fun sanitized(): GameMenuMotionPart = copy(
        from = from.lowercase().takeIf { it in FROMS } ?: FROM_SIDE,
        distance = distance.takeIf { it.isFinite() }?.coerceIn(0f, 1f) ?: 1f,
        scale = scale.takeIf { it.isFinite() }?.coerceIn(MIN_SCALE, MAX_SCALE) ?: 1f,
        durationMs = durationMs.coerceIn(0, MAX_DURATION_MS),
        easing = easing.lowercase().takeIf { it in EASINGS } ?: EASING_STANDARD,
        bounce = bounce.takeIf { it.isFinite() }?.coerceIn(0f, MAX_BOUNCE) ?: 0f
    )

    companion object {
        const val FROM_SIDE = "side"
        const val FROM_OPPOSITE = "opposite"
        const val FROM_TOP = "top"
        const val FROM_BOTTOM = "bottom"
        const val FROM_NONE = "none"
        const val EASING_STANDARD = "standard"
        const val EASING_DECELERATE = "decelerate"
        const val EASING_ACCELERATE = "accelerate"
        const val EASING_LINEAR = "linear"
        const val EASING_SPRING = "spring"
        const val MIN_SCALE = 0.5f
        const val MAX_SCALE = 1.25f
        const val MAX_DURATION_MS = 700
        const val MAX_BOUNCE = 0.8f
        val FROMS = setOf(FROM_SIDE, FROM_OPPOSITE, FROM_TOP, FROM_BOTTOM, FROM_NONE)
        val EASINGS = setOf(EASING_STANDARD, EASING_DECELERATE, EASING_ACCELERATE, EASING_LINEAR, EASING_SPRING)
    }
}

@Serializable
data class GameMenuMotionSpec(
    val enter: GameMenuMotionPart = GameMenuMotionPart(),
    val exit: GameMenuMotionPart = GameMenuMotionPart(durationMs = 130)
) {
    fun sanitized(): GameMenuMotionSpec = GameMenuMotionSpec(enter.sanitized(), exit.sanitized())
}

object GameMenuMotions {
    const val SLIDE = "slide"
    const val FADE = "fade"
    const val ZOOM = "zoom"
    const val RISE = "rise"
    const val DROP = "drop"
    const val SPRING = "spring"
    const val INSTANT = "instant"

    /** Prefix of the saved choice when a Store animation is applied: `store:<id>`. */
    const val STORE_PREFIX = "store:"

    const val DEFAULT = SLIDE

    private val part = GameMenuMotionPart()

    /** Built-in animations in Settings order. SLIDE is the original animation and stays the default. */
    val builtIns: List<Pair<String, GameMenuMotionSpec>> = listOf(
        SLIDE to GameMenuMotionSpec(),
        FADE to GameMenuMotionSpec(
            enter = part.copy(from = GameMenuMotionPart.FROM_NONE, durationMs = 180),
            exit = part.copy(from = GameMenuMotionPart.FROM_NONE, durationMs = 130)
        ),
        ZOOM to GameMenuMotionSpec(
            enter = part.copy(from = GameMenuMotionPart.FROM_NONE, scale = 0.88f, durationMs = 210, easing = GameMenuMotionPart.EASING_DECELERATE),
            exit = part.copy(from = GameMenuMotionPart.FROM_NONE, scale = 0.94f, durationMs = 140)
        ),
        RISE to GameMenuMotionSpec(
            enter = part.copy(from = GameMenuMotionPart.FROM_BOTTOM, distance = 0.14f, durationMs = 230, easing = GameMenuMotionPart.EASING_DECELERATE),
            exit = part.copy(from = GameMenuMotionPart.FROM_BOTTOM, distance = 0.08f, durationMs = 140)
        ),
        DROP to GameMenuMotionSpec(
            enter = part.copy(from = GameMenuMotionPart.FROM_TOP, distance = 0.14f, durationMs = 230, easing = GameMenuMotionPart.EASING_DECELERATE),
            exit = part.copy(from = GameMenuMotionPart.FROM_TOP, distance = 0.08f, durationMs = 140)
        ),
        SPRING to GameMenuMotionSpec(
            enter = part.copy(durationMs = 320, easing = GameMenuMotionPart.EASING_SPRING, bounce = 0.35f),
            exit = part.copy(durationMs = 130)
        ),
        INSTANT to GameMenuMotionSpec(
            enter = part.copy(durationMs = 0),
            exit = part.copy(durationMs = 0)
        )
    )

    private val json = Json {
        ignoreUnknownKeys = true
        explicitNulls = false
    }

    fun isBuiltIn(choice: String): Boolean = builtIns.any { it.first == choice }

    fun storeId(choice: String): String? = choice.takeIf { it.startsWith(STORE_PREFIX) }?.removePrefix(STORE_PREFIX)?.takeIf(String::isNotBlank)

    /** Reads a motion description; null when it is not valid JSON. Values are clamped to safe ranges. */
    fun parse(text: String?): GameMenuMotionSpec? {
        if (text.isNullOrBlank() || text.length > MAX_JSON_CHARS) return null
        return runCatching { json.decodeFromString<GameMenuMotionSpec>(text).sanitized() }.getOrNull()
    }

    fun encode(spec: GameMenuMotionSpec): String = json.encodeToString(GameMenuMotionSpec.serializer(), spec.sanitized())

    /** The animation for a saved [choice]; a Store choice uses [storeJson], the copy saved when it was applied. */
    fun resolve(choice: String?, storeJson: String?): GameMenuMotionSpec {
        builtIns.firstOrNull { it.first == choice }?.let { return it.second }
        if (choice != null && storeId(choice) != null) parse(storeJson)?.let { return it }
        return builtIns.first().second
    }

    const val MAX_JSON_CHARS = 4096
}
