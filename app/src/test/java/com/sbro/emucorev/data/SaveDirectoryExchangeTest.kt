// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

import java.io.File
import java.io.IOException
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class SaveDirectoryExchangeTest {
    @get:Rule val folder = TemporaryFolder()

    private val root by lazy { File(folder.root, "user/00/savedata").apply { mkdirs() } }
    private val work by lazy { File(folder.root, "user/00/.savedata-import") }

    private fun save(id: String, text: String, parent: File = root) = File(parent, id).apply { mkdirs(); resolve("data.bin").writeText(text) }
    private fun incoming(id: String, text: String) = save(id, text, folder.newFolder())
    private fun text(id: String) = File(root, "$id/data.bin").readText()

    @Test
    fun theNewSaveTakesThePlaceWhole() {
        save("A", "old").resolve("left.bin").writeText("x")
        SaveDirectoryExchange.replace(root, mapOf("A" to incoming("A", "new"), "B" to incoming("B", "first")))
        assertEquals("new", text("A"))
        assertEquals("first", text("B"))
        assertFalse(File(root, "A/left.bin").exists())
        assertFalse(work.exists())
    }

    @Test
    fun aFullStorageLeavesEveryOldSave() {
        save("A", "old a")
        save("B", "old b")
        val sources = mapOf("A" to incoming("A", "new a"), "B" to incoming("B", "new b"))
        assertThrows(IOException::class.java) {
            SaveDirectoryExchange.replace(root, sources) { from, to ->
                if (from == sources["B"]) throw IOException("No space left on device")
                val _ = from.copyRecursively(to, overwrite = true)
            }
        }
        assertEquals("old a", text("A"))
        assertEquals("old b", text("B"))
        assertFalse(work.exists())
    }

    @Test
    fun aProcessEndedBetweenTheRenamesGetsItsSaveBack() {
        save("A", "old", File(work, "old").apply { mkdirs() })
        SaveDirectoryExchange.recover(root)
        assertEquals("old", text("A"))
    }

    @Test
    fun aSaveMadeSinceIsNotReplacedByTheOldOne() {
        save("A", "newer")
        save("A", "old", File(work, "old").apply { mkdirs() })
        SaveDirectoryExchange.recover(root)
        assertEquals("newer", text("A"))
        SaveDirectoryExchange.replace(root, mapOf("B" to incoming("B", "b")))
        assertEquals("newer", text("A"))
        assertTrue(File(root, "B").isDirectory)
    }
}
