// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

/** The library looks again when the user copied, replaced or removed a game by hand. */
class InstalledGameFolderStateTest {
    @get:Rule val folder = TemporaryFolder()
    private val repository = InstalledGameRepository()

    private fun game(id: String) = File(folder.root, "$id/sce_sys/param.sfo").apply { parentFile!!.mkdirs(); writeText(id) }

    @Test fun nothingHappenedNothingChanges() {
        game("PCSA00001")
        assertEquals(repository.stateOfFolder(folder.root), repository.stateOfFolder(folder.root))
        assertEquals(repository.stateOfFolder(File(folder.root, "missing")), repository.stateOfFolder(File(folder.root, "none")))
    }

    @Test fun aGameThatCameWentOrFinishedCopyingIsNoticed() {
        game("PCSA00001")
        val before = repository.stateOfFolder(folder.root)
        File(folder.root, "PCSB00002").mkdirs()
        val copying = repository.stateOfFolder(folder.root)
        assertNotEquals(before, copying)
        val sfo = game("PCSB00002")
        val copied = repository.stateOfFolder(folder.root)
        assertNotEquals(copying, copied)
        sfo.setLastModified(sfo.lastModified() + 5000)
        assertNotEquals("replaced by another version", copied, repository.stateOfFolder(folder.root))
        File(folder.root, "PCSB00002").deleteRecursively()
        assertEquals(before, repository.stateOfFolder(folder.root))
    }

    @Test fun filesBesideTheGamesDoNotMatter() {
        game("PCSA00001")
        val before = repository.stateOfFolder(folder.root)
        File(folder.root, "readme.txt").writeText("x")
        assertEquals(before, repository.stateOfFolder(folder.root))
    }
}
