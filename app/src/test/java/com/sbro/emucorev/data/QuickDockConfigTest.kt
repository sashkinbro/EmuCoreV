package com.sbro.emucorev.data

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class QuickDockConfigTest {
    private val ids = QuickDockActionId.entries

    @Test fun blankOrMissingValueGivesDefaults() {
        assertEquals(QuickDockConfig.DEFAULT, QuickDockConfig.parse(null))
        assertEquals(QuickDockConfig.DEFAULT, QuickDockConfig.parse(""))
    }

    @Test fun roundTripKeepsOrderAndFlags() {
        val custom = QuickDockConfig.move(QuickDockConfig.setEnabled(QuickDockConfig.DEFAULT, QuickDockActionId.PAUSE, true), 3, -3)
        assertEquals(custom, QuickDockConfig.parse(QuickDockConfig.serialize(custom)))
        assertEquals(QuickDockActionId.PAUSE, custom.first().id)
    }

    @Test fun unknownKeysIncludingXsTurboAreDropped() {
        assertNull("the Vita core has no fast-forward", QuickDockActionId.fromKey("turbo"))
        val parsed = QuickDockConfig.parse("menu:1,turbo:1,save:0,menu:0")
        assertEquals(ids.size, parsed.size)
        assertEquals(QuickDockEntry(QuickDockActionId.MENU, true), parsed[0])
        assertEquals(QuickDockEntry(QuickDockActionId.SAVE, false), parsed[1])
    }

    @Test fun allHiddenFallsBackToDefaults() {
        assertEquals(QuickDockConfig.DEFAULT, QuickDockConfig.parse(ids.joinToString(",") { "${it.key}:0" }))
    }

    @Test fun lastShownButtonCannotBeHidden() {
        val onlySave = ids.map { QuickDockEntry(it, it == QuickDockActionId.SAVE) }
        assertEquals(onlySave, QuickDockConfig.setEnabled(onlySave, QuickDockActionId.SAVE, false))
    }

    @Test fun menuIsAddedWhenTheDockIsTheOnlyWayToIt() {
        val noMenu = QuickDockConfig.setEnabled(QuickDockConfig.DEFAULT, QuickDockActionId.MENU, false)
        assertTrue(QuickDockActionId.MENU !in QuickDockConfig.visible(noMenu, menuReachableOtherwise = true))
        assertEquals(QuickDockActionId.MENU, QuickDockConfig.visible(noMenu, menuReachableOtherwise = false).last())
    }

    @Test fun atMostFiveButtonsAreShown() {
        val all = QuickDockConfig.parse(ids.joinToString(",") { "${it.key}:1" })
        assertEquals(QuickDockConfig.MAX_VISIBLE, all.count { it.enabled })
        assertEquals(all, QuickDockConfig.setEnabled(all, all.first { !it.enabled }.id, true))
    }
}
