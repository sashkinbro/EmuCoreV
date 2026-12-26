// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import java.io.File
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class StorageCopyTest {
    @get:Rule val folder = TemporaryFolder()

    private val a by lazy { folder.newFolder("a") }
    private val b by lazy { folder.newFolder("b") }
    private val replaced by lazy { File(folder.root, "replaced") }
    private val time = 1_700_000_000_000L

    private fun File.put(path: String, text: String, at: Long) = resolve(path).apply { parentFile!!.mkdirs(); writeText(text); setLastModified(at) }

    @Test
    fun movingThereBackAndThereAgainTakesTheLastSave() {
        val path = "ux0/user/00/savedata/X/data"
        a.put(path, "one", time)
        StorageCopy(replaced).copy(a, b)
        b.put(path, "two", time + 60_000)
        StorageCopy(replaced).copy(b, a)
        assertEquals("two", a.resolve(path).readText())
        a.put(path, "SIX", time + 120_000)
        StorageCopy(replaced).copy(a, b)
        assertEquals("SIX", b.resolve(path).readText())
        assertEquals(time + 120_000, b.resolve(path).lastModified())
    }

    @Test
    fun aCutFileIsWrittenAgain() {
        a.put("ux0/app/X/eboot.bin", "whole file", time)
        b.put("ux0/app/X/eboot.bin", "whole", time + 60_000)
        StorageCopy(replaced).copy(a, b)
        assertEquals("whole file", b.resolve("ux0/app/X/eboot.bin").readText())
    }

    @Test
    fun aNewerSaveInTheTargetStays() {
        a.put("ux0/user/00/savedata/X/data", "old", time)
        b.put("ux0/user/00/savedata/X/data", "newer", time + 60_000)
        StorageCopy(replaced).copy(a, b)
        assertEquals("newer", b.resolve("ux0/user/00/savedata/X/data").readText())
    }

    @Test
    fun whatIsTheSameIsNotCopiedAndPartsAreNotLeft() {
        a.put("x/one", "1", time)
        a.resolve("ux0/app/X.install-aa11").mkdirs()
        StorageCopy(replaced).copy(a, b)
        val counts = IntArray(2)
        StorageCopy { copied, skipped, _ -> counts[0] += copied; counts[1] += skipped }.copy(a, b)
        assertArrayEquals(intArrayOf(0, 1), counts)
        assertFalse(b.resolve("ux0/app/X.install-aa11").exists())
        assertEquals(listOf("one"), b.resolve("x").list()!!.toList())
    }

    @Test
    fun aSaveIsTakenWholeAndTheReplacedOneIsKept() {
        val save = "ux0/user/00/savedata/X"
        a.put("$save/slot0", "a0", time + 1)
        a.put("$save/slot1", "a1", time + 120_000) // the newest file is here
        b.put("$save/slot0", "b0", time + 60_000)
        b.put("$save/slot2", "b2", time + 60_000)
        StorageCopy(replaced).copy(a, b)
        assertEquals(setOf("slot0", "slot1"), b.resolve(save).list()!!.toSet())
        assertEquals("a0", b.resolve("$save/slot0").readText())
        assertEquals("b0", replaced.resolve("$save/slot0").readText())
        assertEquals("b2", replaced.resolve("$save/slot2").readText())
    }

    @Test
    fun theProgressOfTheTargetIsNeverLostToAFreshStart() {
        val trophies = "ux0/user/00/trophy/data/NPWR00001_00/TROPUSR.DAT"
        val homebrew = "ux0/data/game/save.bin"
        a.put(trophies, "thirty hours", time)
        a.put(homebrew, "far", time)
        b.put(trophies, "fresh", time + 60_000)
        b.put(homebrew, "new", time + 60_000)
        StorageCopy(replaced).copy(b, a) // back, with the short game on the other storage
        assertEquals("fresh", a.resolve(trophies).readText())
        assertEquals("thirty hours", replaced.resolve(trophies).readText())
        assertEquals("far", replaced.resolve(homebrew).readText())
        a.put("ux0/pspemu/save", "mine is the newer", time + 60_000)
        b.put("ux0/pspemu/save", "old", time)
        StorageCopy(File(folder.root, "again")).copy(b, a)
        assertEquals("mine is the newer", a.resolve("ux0/pspemu/save").readText())
        assertFalse(folder.root.resolve("again").exists())
    }
}
