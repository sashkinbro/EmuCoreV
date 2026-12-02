// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

package com.sbro.emucorev.core.downloads

import java.io.File
import java.nio.ByteBuffer
import java.nio.file.Files
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class GuestDownloadCleanupTest {
    private val now = 10_000_000L
    private val old = now - GuestDownloadCleanup.RECENT_MS - 1

    private val mgs3 = "EP0101-PCSB00176_00-MGSHDVITA0000000"
    private val rcc = "EP9000-PCSF00482_00-0000000000000RCC"

    /** A package header as the installer reads it: 0xC0 bytes plus the info records (content type 0x15 by default). */
    private fun pkgBytes(contentId: String, contentType: Int = 0x15, totalSize: Long = 1_921_876_800L): ByteArray {
        val buffer = ByteBuffer.allocate(0x200)
        buffer.putInt(0, 0x7F504B47)
        buffer.putInt(8, 0xC0)       // info offset
        buffer.putInt(0x0C, 2)       // info count
        buffer.putLong(0x18, totalSize)
        contentId.toByteArray(Charsets.US_ASCII).forEachIndexed { i, b -> buffer.put(0x30 + i, b) }
        buffer.putInt(0xC0, 1); buffer.putInt(0xC4, 4); buffer.putInt(0xC8, 2)               // record 1
        buffer.putInt(0xCC, 2); buffer.putInt(0xD0, 4); buffer.putInt(0xD4, contentType)     // record 2: content type
        return buffer.array()
    }

    private fun tempDir(): File = Files.createTempDirectory("guest-cleanup").toFile().apply { deleteOnExit() }

    private fun candidate(path: String, header: PkgHeaderInfo?, length: Long = header?.totalSize ?: 0L, modified: Long = old) =
        GuestDownloadCleanup.Candidate(path, length, modified, header)

    private fun header(contentId: String, type: Int = 0x15, total: Long = 1_000L) = PkgHeaderInfo(contentId, type, total)

    private fun entry(path: String, phase: GuestTransferPhase) =
        GuestTransferRecord(key = path, filePath = path, phase = phase.name, bgdlId = 1)

    private fun install(root: File, titleId: String, withEboot: Boolean = true) {
        val app = File(root, "ux0/app/$titleId")
        File(app, "sce_sys").mkdirs()
        File(app, "sce_sys/param.sfo").writeText("sfo")
        if (withEboot) File(app, "eboot.bin").writeText("elf")
    }

    @Test
    fun headerReaderReadsContentIdTypeAndSizeBeyondFourGiB() {
        val dir = tempDir()
        val file = File(dir, "a.pkg").apply { writeBytes(pkgBytes(rcc, 0x15, 3_524_332_656L)) }
        val header = PkgHeaderReader.read(file)!!
        assertEquals(rcc, header.contentId)
        assertEquals(0x15, header.contentType)
        assertEquals(3_524_332_656L, header.totalSize)
        assertEquals("PCSF00482", header.titleId)
        val big = File(dir, "b.pkg").apply { writeBytes(pkgBytes(mgs3, 0x16, 0x1_2345_6789L)) }
        assertEquals(0x1_2345_6789L, PkgHeaderReader.read(big)!!.totalSize)
        assertEquals(0x16, PkgHeaderReader.read(big)!!.contentType)
    }

    @Test
    fun headerReaderRejectsGarbageAndTruncatedFiles() {
        val dir = tempDir()
        assertNull(PkgHeaderReader.read(File(dir, "missing.pkg")))
        assertNull(PkgHeaderReader.read(File(dir, "short.pkg").apply { writeBytes(ByteArray(40)) }))
        assertNull(PkgHeaderReader.read(File(dir, "zero.pkg").apply { writeBytes(ByteArray(0x200)) }))
        // a download that has only its first bytes still has a header
        assertEquals(mgs3, PkgHeaderReader.read(File(dir, "head.pkg").apply { writeBytes(pkgBytes(mgs3).copyOf(0xD8)) })!!.contentId)
    }

    @Test
    fun gameIsInstalledOnlyWithParamSfoAndEboot() {
        val root = tempDir()
        val h = header(mgs3)
        assertFalse(InstalledContent.isComplete(root, h))
        install(root, "PCSB00176", withEboot = false)
        assertFalse(InstalledContent.isComplete(root, h))
        install(root, "PCSB00176")
        assertTrue(InstalledContent.isComplete(root, h))
        // a staging directory of an unfinished install is not the title
        val other = tempDir()
        File(other, "ux0/app/PCSB00176.pkg-ab12/sce_sys").mkdirs()
        File(other, "ux0/app/PCSB00176.pkg-ab12/sce_sys/param.sfo").writeText("x")
        assertFalse(InstalledContent.isComplete(other, h))
    }

    @Test
    fun dlcAndThemeAreInstalledWhenTheirDirectoryHasContent() {
        val root = tempDir()
        val dlcId = "EP0101-PCSB00176_00-DLC0000000000001"
        val dlc = header(dlcId, 0x16)
        assertFalse(InstalledContent.isComplete(root, dlc))
        File(root, "ux0/addcont/PCSB00176/DLC0000000000001").mkdirs()
        assertFalse(InstalledContent.isComplete(root, dlc)) // empty directory
        File(root, "ux0/addcont/PCSB00176/DLC0000000000001/pack.bin").writeText("x")
        assertTrue(InstalledContent.isComplete(root, dlc))

        val themeId = "EP0101-PCSB00999_00-THEME00000000001"
        val theme = header(themeId, 0x1F)
        assertFalse(InstalledContent.isComplete(root, theme))
        File(root, "ux0/theme/$themeId").mkdirs()
        File(root, "ux0/theme/$themeId/theme.xml").writeText("x")
        assertTrue(InstalledContent.isComplete(root, theme))
    }

    @Test
    fun unknownContentTypeOrShortContentIdIsNeverInstalled() {
        val root = tempDir()
        install(root, "PCSB00176")
        assertFalse(InstalledContent.isComplete(root, header(mgs3, 0)))
        assertFalse(InstalledContent.isComplete(root, header("EP0101-PCSB00176", 0x15)))
    }

    @Test
    fun installedTitleLosesItsPackage() {
        val files = listOf(
            candidate("/d/mgs3.pkg", header(mgs3)),
            candidate("/d/rcc.pkg", header(rcc)),
        )
        val plan = GuestDownloadCleanup.plan(files, emptyList(), emptySet(), now) { it.contentId == mgs3 }
        assertEquals(listOf("/d/mgs3.pkg"), plan.map { it.path })
    }

    @Test
    fun packagesInUseOrAwaitingRetryAreNeverDeleted() {
        val files = listOf("/d/q.pkg", "/d/dl.pkg", "/d/paused.pkg", "/d/ready.pkg", "/d/installing.pkg", "/d/failed.pkg")
            .map { candidate(it, header(mgs3)) }
        val entries = listOf(
            entry("/d/q.pkg", GuestTransferPhase.QUEUED), entry("/d/dl.pkg", GuestTransferPhase.DOWNLOADING),
            entry("/d/paused.pkg", GuestTransferPhase.PAUSED), entry("/d/ready.pkg", GuestTransferPhase.DOWNLOADED),
            entry("/d/installing.pkg", GuestTransferPhase.INSTALLING), entry("/d/failed.pkg", GuestTransferPhase.INSTALL_FAILED),
        )
        // even though the title is installed in every case
        assertTrue(GuestDownloadCleanup.plan(files, entries, emptySet(), now) { true }.isEmpty())
    }

    @Test
    fun finishedInstallEntryDoesNotProtectItsPackage() {
        val files = listOf(candidate("/d/done.pkg", header(mgs3)))
        val entries = listOf(entry("/d/done.pkg", GuestTransferPhase.INSTALLED))
        assertEquals(1, GuestDownloadCleanup.plan(files, entries, emptySet(), now) { true }.size)
    }

    @Test
    fun aDownloadInProgressIsNeverDeleted() {
        val partial = candidate("/d/part.pkg", header(mgs3), length = 500L, modified = now - 1_000)
        // written a moment ago: DownloadManager is still appending (no registry entry needed)
        assertTrue(GuestDownloadCleanup.plan(listOf(partial), emptyList(), emptySet(), now) { true }.isEmpty())
        // DownloadManager reports it running although it has been quiet
        val quiet = candidate("/d/part.pkg", header(mgs3), length = 500L)
        assertTrue(GuestDownloadCleanup.plan(listOf(quiet), emptyList(), setOf("/d/part.pkg"), now) { true }.isEmpty())
    }

    @Test
    fun partialDuplicateGoesWhenACompleteCopyExists() {
        val complete = candidate("/d/game.pkg", header(mgs3, total = 1_000), length = 1_000)
        val partial = candidate("/d/game-97dac612.pkg", header(mgs3, total = 1_000), length = 400)
        val plan = GuestDownloadCleanup.plan(listOf(complete, partial), emptyList(), emptySet(), now) { false }
        assertEquals(listOf("/d/game-97dac612.pkg"), plan.map { it.path })
    }

    @Test
    fun partialDuplicateGoesWhenTheOtherIsInUse() {
        val inUse = candidate("/d/game.pkg", header(mgs3, total = 1_000), length = 700)
        val partial = candidate("/d/game-97dac612.pkg", header(mgs3, total = 1_000), length = 400)
        val entries = listOf(entry("/d/game.pkg", GuestTransferPhase.DOWNLOADING))
        val plan = GuestDownloadCleanup.plan(listOf(inUse, partial), entries, emptySet(), now) { false }
        assertEquals(listOf("/d/game-97dac612.pkg"), plan.map { it.path })
    }

    @Test
    fun twoPartialCopiesKeepExactlyOne() {
        val longer = candidate("/d/a.pkg", header(mgs3, total = 1_000), length = 600)
        val shorter = candidate("/d/b.pkg", header(mgs3, total = 1_000), length = 300)
        assertEquals(listOf("/d/b.pkg"), GuestDownloadCleanup.plan(listOf(longer, shorter), emptyList(), emptySet(), now) { false }.map { it.path })
        val tieA = candidate("/d/a.pkg", header(mgs3, total = 1_000), length = 300)
        val tieB = candidate("/d/b.pkg", header(mgs3, total = 1_000), length = 300)
        assertEquals(listOf("/d/b.pkg"), GuestDownloadCleanup.plan(listOf(tieA, tieB), emptyList(), emptySet(), now) { false }.map { it.path })
    }

    @Test
    fun aLonePartialOrAnUnreadableFileIsKept() {
        val lone = candidate("/d/lone.pkg", header(mgs3, total = 1_000), length = 300)
        val unreadable = candidate("/d/odd.pkg", null, length = 77)
        val other = candidate("/d/other.pkg", header(rcc, total = 1_000), length = 1_000)
        assertTrue(GuestDownloadCleanup.plan(listOf(lone, unreadable, other), emptyList(), emptySet(), now) { false }.isEmpty())
    }

    @Test
    fun completeUninstalledPackageIsKept() {
        // downloaded but its title is not (fully) installed: it may still be needed
        val files = listOf(candidate("/d/rcc.pkg", header(rcc, total = 1_000), length = 1_000))
        assertTrue(GuestDownloadCleanup.plan(files, emptyList(), emptySet(), now) { false }.isEmpty())
    }
}
