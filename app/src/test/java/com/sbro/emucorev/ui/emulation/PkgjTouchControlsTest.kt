/*
 * EmuCoreV project
 * Copyright (C) 2026 EmuCoreV team
 */
package com.sbro.emucorev.ui.emulation

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class PkgjTouchControlsTest {
    private val defaults = buildDefaultTouchLayout(800f, 400f, true, 0.9f, 1f, 16f, 22f, 22f)

    @Test fun detectsPkgjByTitleIdOrExactName() {
        assertTrue(isPkgjTitle("PKGJ00000"))
        assertTrue(isPkgjTitle(" pkgj00000 "))
        assertTrue(isPkgjTitle(null, "PKGj"))
        assertTrue(isPkgjTitle("", "pkgj"))
        assertFalse(isPkgjTitle("PCSE00000", "PKGj"))
        assertFalse(isPkgjTitle("PCSE00000"))
        assertFalse(isPkgjTitle(null, "PKGj Manager Clone"))
        assertFalse(isPkgjTitle(null, null))
    }

    @Test fun pkgjKeepsOnlyUsedControls() {
        val ids = filterTouchLayoutForTitle(defaults, "PKGJ00000").map { it.id }.toSet()
        assertEquals(PKGJ_TOUCH_CONTROL_IDS, ids)
        assertFalse(TouchControlIds.L1 in ids || TouchControlIds.R1 in ids || TouchControlIds.L2 in ids)
        assertFalse(TouchControlIds.LEFT_STICK in ids || TouchControlIds.RIGHT_STICK in ids)
        assertFalse(TouchControlIds.TOUCH in ids)
        assertFalse(TouchControlIds.START in ids || TouchControlIds.SELECT in ids)
    }

    @Test fun pkgjDropsCustomControlsBoundToUnusedActions() {
        val keep = TouchControlElement("custom_a", 0.1f, 0.1f, 0.1f, 0.1f, actionId = TouchControlIds.CROSS)
        val drop = TouchControlElement("custom_b", 0.1f, 0.1f, 0.1f, 0.1f, actionId = TouchControlIds.L1)
        val combo = TouchControlElement("custom_c", 0.1f, 0.1f, 0.1f, 0.1f,
            actionId = TouchControlIds.CROSS, secondaryActionId = TouchControlIds.R1)
        val out = filterTouchLayoutForTitle(listOf(keep, drop, combo), "PKGJ00000")
        assertEquals(listOf(keep), out)
    }

    @Test fun otherGamesAreUntouched() {
        assertEquals(defaults, filterTouchLayoutForTitle(defaults, "PCSE00001"))
        assertEquals(defaults, filterTouchLayoutForTitle(defaults, "PCSE00001", "PKGj"))
        assertEquals(defaults, filterTouchLayoutForTitle(defaults, null, null))
    }
}
