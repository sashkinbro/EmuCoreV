// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.emulation

/**
 * Undo / redo for the touch layout editor. The editor commits on every drag frame, so commits that
 * follow each other within [coalesceMs] are one step: a whole drag undoes in one tap.
 */
internal class TouchLayoutHistory<T>(
    private val limit: Int = DEFAULT_LIMIT,
    private val coalesceMs: Long = DEFAULT_COALESCE_MS,
    private val clock: () -> Long = System::currentTimeMillis
) {
    private val undoStack = ArrayDeque<T>()
    private val redoStack = ArrayDeque<T>()
    private var lastRecordAt: Long? = null

    val canUndo: Boolean get() = undoStack.isNotEmpty()
    val canRedo: Boolean get() = redoStack.isNotEmpty()

    /** Call with the state before a change. */
    fun record(before: T) {
        val now = clock()
        val last = lastRecordAt
        lastRecordAt = now
        redoStack.clear()
        if (last != null && undoStack.isNotEmpty() && now - last < coalesceMs) return
        undoStack.addLast(before)
        while (undoStack.size > limit) undoStack.removeFirst()
    }

    /** The state to go back to, or null; [current] becomes redoable. */
    fun undo(current: T): T? {
        val previous = undoStack.removeLastOrNull() ?: return null
        redoStack.addLast(current)
        lastRecordAt = null
        return previous
    }

    /** The state to go forward to, or null; [current] becomes undoable. */
    fun redo(current: T): T? {
        val next = redoStack.removeLastOrNull() ?: return null
        undoStack.addLast(current)
        lastRecordAt = null
        return next
    }

    fun clear() {
        undoStack.clear()
        redoStack.clear()
        lastRecordAt = null
    }

    companion object {
        const val DEFAULT_LIMIT = 50
        const val DEFAULT_COALESCE_MS = 500L
    }
}
