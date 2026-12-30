// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class InstallLeftoversTest {
    @get:Rule val folder = TemporaryFolder()

    private val now = 1_800_000_000_000L
    private val old = now - 60 * 60 * 1000L

    private fun directory(path: String, time: Long = old) = File(folder.root, path).apply {
        mkdirs()
        resolve("eboot.bin").writeText(path)
        setLastModified(time)
    }

    @Test
    fun aTitleIsNotALeftoverAndALeftoverIsNotATitle() {
        listOf("PCSE00120", "PCSE00120_dec", "My.Homebrew", "VITASHELL", "x.pkg-").forEach { assertFalse(it, InstallLeftovers.isLeftover(it)) }
        listOf("pkg", "install", "patch", "promote", "backup", "merge").forEach {
            assertEquals("PCSE00120", InstallLeftovers.ownerOf("PCSE00120.$it-1a2b-3c4d-5e6f-7081"))
        }
        assertTrue(InstallLeftovers.isLeftover("PCSE00120.pkg-1a2b-3c4d_dec"))
        assertNull(InstallLeftovers.ownerOf("PCSE00120"))
    }

    @Test
    fun theOnlyCopyOfATitleGoesBack() {
        directory("app/PCSE00120.backup-aa11", now)
        directory("app/PCSE00120.install-bb22")
        InstallLeftovers.sweep(folder.root, now)
        assertEquals("app/PCSE00120.backup-aa11", File(folder.root, "app/PCSE00120/eboot.bin").readText())
        assertEquals(listOf("PCSE00120"), File(folder.root, "app").list()!!.toList())
    }

    @Test
    fun aStoppedPatchWaitsForItsGameAndGoesWithIt() {
        directory("app/PCSE00120")
        directory("app/PCSE00120.merge-aa11")
        directory("app/PCSE00121.merge-bb22")
        assertEquals(1, InstallLeftovers.sweep(folder.root, now))
        assertEquals(setOf("PCSE00120", "PCSE00120.merge-aa11"), File(folder.root, "app").list()!!.toSet())
    }

    @Test
    fun rubbishGoesAndWhatIsBeingWrittenStays() {
        directory("app/PCSE00120")
        directory("app/PCSE00120.backup-aa11")
        directory("app/PCSE00121.install-bb22", now - 1000)
        directory("addcont/PCSE00120/DLC1")
        directory("addcont/PCSE00120/DLC1.promote-cc33")
        assertEquals(2, InstallLeftovers.sweep(folder.root, now))
        assertEquals(setOf("PCSE00120", "PCSE00121.install-bb22"), File(folder.root, "app").list()!!.toSet())
        assertEquals(listOf("DLC1"), File(folder.root, "addcont/PCSE00120").list()!!.toList())
    }
}
