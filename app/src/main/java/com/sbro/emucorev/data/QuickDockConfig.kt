// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

/**
 * A button that can appear in the edge handle's quick-actions dock. EmuCoreX's fast-forward button
 * is left out: the Vita core runs on real time and has no fast-forward.
 */
enum class QuickDockActionId(val key: String, val enabledByDefault: Boolean) {
    SAVE("save", true),
    LOAD("load", true),
    SCREENSHOT("screenshot", true),
    PAUSE("pause", false),
    CONTROLS("controls", false),
    MENU("menu", true),
    /** Moves the game to the second display and back; shown only while one is connected. */
    SWAP_SCREENS("swap_screens", false),
    /** The walkthroughs of the game, read over it. */
    GUIDE("guide", false);

    companion object {
        fun fromKey(key: String): QuickDockActionId? = entries.firstOrNull { it.key == key }
    }
}

/** One dock button with whether it is shown; the list order is the dock order. */
data class QuickDockEntry(val id: QuickDockActionId, val enabled: Boolean)

/**
 * Stored as `save:1,load:1,...`: every known button in order with an on/off flag, so the order of
 * hidden buttons survives too. Unknown keys are dropped and buttons added in a later version are
 * appended with their default, so old and future values always parse.
 */
object QuickDockConfig {
    /** The dock is a slim strip, not a second menu: at most this many buttons. */
    const val MAX_VISIBLE = 5

    val DEFAULT: List<QuickDockEntry> = QuickDockActionId.entries.map { QuickDockEntry(it, it.enabledByDefault) }

    fun parse(raw: String?): List<QuickDockEntry> {
        if (raw.isNullOrBlank()) return DEFAULT
        val seen = LinkedHashMap<QuickDockActionId, Boolean>()
        raw.split(',').forEach { token ->
            val parts = token.trim().split(':')
            val id = QuickDockActionId.fromKey(parts[0].trim()) ?: return@forEach
            if (id !in seen) seen[id] = parts.getOrNull(1)?.trim() != "0"
        }
        QuickDockActionId.entries.forEach { if (it !in seen) seen[it] = it.enabledByDefault }
        var shown = 0
        val entries = seen.map { (id, enabled) ->
            // Values written before the limit (or edited by hand) keep only the first buttons.
            val keep = enabled && shown < MAX_VISIBLE
            if (keep) shown++
            QuickDockEntry(id, keep)
        }
        return if (entries.none { it.enabled }) DEFAULT else entries
    }

    fun serialize(entries: List<QuickDockEntry>): String =
        entries.joinToString(",") { "${it.id.key}:${if (it.enabled) 1 else 0}" }

    /** The buttons to show, in order; the menu is always kept when the handle has no other way to it. */
    fun visible(entries: List<QuickDockEntry>, menuReachableOtherwise: Boolean): List<QuickDockActionId> {
        val shown = entries.filter { it.enabled }.map { it.id }.take(MAX_VISIBLE)
        return if (!menuReachableOtherwise && QuickDockActionId.MENU !in shown) shown.take(MAX_VISIBLE - 1) + QuickDockActionId.MENU else shown
    }

    fun move(entries: List<QuickDockEntry>, index: Int, delta: Int): List<QuickDockEntry> {
        val target = index + delta
        if (index !in entries.indices || target !in entries.indices) return entries
        return entries.toMutableList().apply { add(target, removeAt(index)) }
    }

    /** Turns a button on or off; the last shown button cannot be turned off, nor a sixth turned on. */
    fun setEnabled(entries: List<QuickDockEntry>, id: QuickDockActionId, enabled: Boolean): List<QuickDockEntry> {
        if (!enabled && entries.count { it.enabled } <= 1 && entries.any { it.id == id && it.enabled }) return entries
        if (enabled && entries.count { it.enabled } >= MAX_VISIBLE && entries.none { it.id == id && it.enabled }) return entries
        return entries.map { if (it.id == id) it.copy(enabled = enabled) else it }
    }
}
