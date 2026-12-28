// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

/**
 * A game can run, with sound and controls, while the screen stays black: a driver that leaves out commands, a dead surface,
 * a damaged pipeline cache. This counts how long the game hands over pictures that are all black and says what to do about it.
 * Once a picture was seen there is nothing left to watch, so a game that works pays nothing after its first seconds.
 */
internal class PictureWatch(private val learnedMs: Long, private var mayRestart: Boolean) {
    enum class Action { NOTHING, SEEN, NEW_SURFACE, RESTART }

    private var pictures = UNKNOWN
    private var surfaces = 0
    private var restarted = false

    /** How long the game has been drawing without a picture on the screen. */
    var blackMs = 0L
        private set

    val budgetMs = budget(learnedMs)

    /** Did the game draw since the last look? A game that loads, waits or is paused does not count. [now]: pictures so far, negative = cannot be told. */
    fun drew(now: Long): Boolean {
        val before = pictures
        pictures = now
        return before >= 0 && now - before >= MIN_PICTURES
    }

    /** A quick save was loaded: it may stand at a dark loading screen for long, and starting the game again would throw it away. */
    fun stateLoaded() {
        mayRestart = false
    }

    /** One look at the screen, [elapsedMs] after the last one, of a game that drew. [black] is null when the screen could not be read. */
    fun look(black: Boolean?, elapsedMs: Long): Action {
        if (black == null) return Action.NOTHING
        if (!black) return Action.SEEN
        blackMs += elapsedMs
        if (blackMs >= budgetMs) {
            if (!mayRestart || restarted) return Action.NOTHING
            restarted = true
            return Action.RESTART
        }
        if (surfaces < NEW_SURFACES && blackMs >= budgetMs * (surfaces + 1) / (NEW_SURFACES + 1)) {
            surfaces++
            return Action.NEW_SURFACE
        }
        return Action.NOTHING
    }

    companion object {
        const val UNKNOWN = -1L
        const val MIN_PICTURES = 5L
        const val NEW_SURFACES = 2
        const val SAMPLE_WIDTH = 96
        const val SAMPLE_HEIGHT = 54
        private const val BRIGHT = 24

        /** A game that is known to be black for long at its start gets the time it needs. */
        fun budget(learnedMs: Long): Long = if (learnedMs <= 0) 60_000 else (3 * learnedMs + 10_000).coerceIn(25_000, 180_000)

        /** Only the middle counts: the messages of the emulator stand at the edges, over a black game too. */
        fun isBlack(argb: IntArray, width: Int, height: Int): Boolean {
            var bright = 0
            var all = 0
            for (y in height * 15 / 100 until height * 85 / 100) for (x in width / 10 until width * 9 / 10) {
                val p = argb[y * width + x]
                if (maxOf(p shr 16 and 0xFF, p shr 8 and 0xFF, p and 0xFF) > BRIGHT) bright++
                all++
            }
            return bright * 250 < all
        }
    }
}
