// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

import org.junit.Assert.assertEquals
import org.junit.Test

class CustomizationPreferencesTest {
    @Test
    fun drawerOrderKeepsEveryItemOnceAndPutsNewOnesInTheirPlace() {
        assertEquals(DefaultDrawerItemOrder, sanitizeDrawerItemOrder(null))
        assertEquals(DrawerItemId.entries.toSet(), DefaultDrawerItemOrder.toSet())
        assertEquals(DrawerItemId.entries.size, DefaultDrawerItemOrder.size)
        val moved = DefaultDrawerItemOrder.toMutableList().apply { add(0, removeAt(indexOf(DrawerItemId.HUB))) }
        assertEquals(moved, sanitizeDrawerItemOrder(moved.joinToString(",") { it.name }))
        val unknown = (moved - DrawerItemId.PROJECTS).joinToString(",") { it.name }
        val filled = sanitizeDrawerItemOrder("$unknown,HUB,NOTHING")
        assertEquals(DrawerItemId.entries.size, filled.size)
        assertEquals(DrawerItemId.APP_SETTINGS, filled[filled.indexOf(DrawerItemId.PROJECTS) - 1])
        assertEquals(DrawerItemId.HUB, DrawerGroupId.QUICK.ordered(filled).first())
    }

    @Test
    fun aRequiredDrawerItemCannotBeHidden() {
        assertEquals(
            setOf(DrawerItemId.HUB, DrawerItemId.FEEDBACK),
            sanitizeHiddenDrawerItems("hub, FEEDBACK,LIBRARY,APP_SETTINGS,PROJECTS,NOTHING")
        )
    }
}
