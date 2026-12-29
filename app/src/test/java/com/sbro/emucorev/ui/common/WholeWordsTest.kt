// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class WholeWordsTest {
    @Test
    fun knowsATornWord() {
        assertTrue(tearsWord("PlayStation 2 BIOS", 7))
        assertTrue(tearsWord("Продовжити", 9))
        assertFalse(tearsWord("PlayStation 2 BIOS", 12))
        assertFalse(tearsWord("PlayStation 2 BIOS", 11))
        assertFalse(tearsWord("Spider-Man", 7))
    }

    @Test
    fun aLineMayEndAnywhereWithoutSpaces() {
        assertFalse(tearsWord("ゲームを再開する", 4))
        assertFalse(tearsWord("继续游戏", 2))
        assertFalse(tearsWord("계속하기", 2))
    }

    @Test
    fun theEndOfTheTextTearsNothing() {
        assertFalse(tearsWord("BIOS", 4))
        assertFalse(tearsWord("", 0))
    }
}
