package com.sbro.emucorev.ui.emulation

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class TouchLayoutHistoryTest {
    private var now = 0L
    private val history = TouchLayoutHistory<String>(limit = 3, coalesceMs = 500L, clock = { now })

    private fun change(before: String) {
        now += 1_000L
        history.record(before)
    }

    @Test fun undoAndRedoWalkTheStates() {
        change("a"); change("b")
        assertEquals("b", history.undo("c"))
        assertEquals("a", history.undo("b"))
        assertNull(history.undo("a"))
        assertEquals("b", history.redo("a"))
        assertEquals("c", history.redo("b"))
        assertFalse(history.canRedo)
    }

    @Test fun aDragIsOneStep() {
        history.record("a")
        now += 100L; history.record("a1")
        now += 100L; history.record("a2")
        assertEquals("a", history.undo("a3"))
        assertFalse(history.canUndo)
    }

    @Test fun aNewChangeDropsRedoAndTheLimitHolds() {
        change("a"); change("b"); change("c"); change("d")
        assertEquals("d", history.undo("e"))
        assertTrue(history.canRedo)
        change("d")
        assertFalse(history.canRedo)
        assertEquals("d", history.undo("x"))
        assertEquals("c", history.undo("d"))
        assertEquals("b", history.undo("c"))
        assertNull("oldest state fell off", history.undo("b"))
    }
}
