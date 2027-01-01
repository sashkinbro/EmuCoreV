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

import com.sbro.emucorev.core.downloads.GuestTransferLogic.STATUS_FAILED
import com.sbro.emucorev.core.downloads.GuestTransferLogic.STATUS_PAUSED
import com.sbro.emucorev.core.downloads.GuestTransferLogic.STATUS_PENDING
import com.sbro.emucorev.core.downloads.GuestTransferLogic.STATUS_RUNNING
import com.sbro.emucorev.core.downloads.GuestTransferLogic.STATUS_SUCCESSFUL
import com.sbro.emucorev.core.vita.HostNetworkState
import java.io.File
import java.nio.file.Files
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class GuestTransferLogicTest {
    private fun record(
        key: String,
        url: String = "",
        dmId: Long = -1L,
        phase: GuestTransferPhase = GuestTransferPhase.QUEUED,
        titleId: String = "",
        contentId: String = "",
        updatedAtMs: Long = 0L,
        filePath: String = "",
    ) = GuestTransferRecord(
        key = key, url = url, dmId = dmId, phase = phase.name, titleId = titleId,
        contentId = contentId, updatedAtMs = updatedAtMs, filePath = filePath
    )

    /** Uncharted over PKGj, 1 Jan 2027: the install failed without a word, 4.9 GB were free beside its package of 3.1 GB. */
    @Test
    fun tellsWhenTheStorageIsTooSmallForTheInstall() {
        val pkg = 3_121_105_264L
        val slack = 64L * 1024 * 1024
        fun needed(phase: GuestTransferPhase, onDisk: Long, free: Long) = GuestTransferLogic.storageNeeded(phase, pkg, onDisk, free)
        assertEquals(0L, needed(GuestTransferPhase.INSTALL_FAILED, pkg, 4_934_291_456L))
        assertEquals(0L, needed(GuestTransferPhase.DOWNLOADING, pkg, pkg + slack))
        assertEquals(pkg + slack, needed(GuestTransferPhase.DOWNLOADING, pkg, pkg + slack - 1))
        assertEquals(pkg + slack, needed(GuestTransferPhase.INSTALL_FAILED, pkg, 1_000_000_000L))
        // nothing reserved yet: the package itself needs its place too
        assertEquals(2 * pkg + slack, needed(GuestTransferPhase.QUEUED, 0L, pkg + slack))
        // the install holds its copy already, is done, or nothing is known
        assertEquals(0L, needed(GuestTransferPhase.INSTALLING, pkg, 1L))
        assertEquals(0L, needed(GuestTransferPhase.INSTALLED, 0L, 1L))
        assertEquals(0L, needed(GuestTransferPhase.DOWNLOAD_FAILED, 0L, 1L))
        assertEquals(0L, needed(GuestTransferPhase.DOWNLOADING, pkg, 0L))
        assertEquals(0L, GuestTransferLogic.storageNeeded(GuestTransferPhase.DOWNLOADING, -1L, 0L, 1L))
    }

    @Test
    fun registryJsonRoundTripsAndToleratesGarbage() {
        val entries = listOf(
            GuestTransferRecord(
                key = "42", url = "http://zeus.dl.playstation.net/a.pkg", filePath = "/x/a.pkg", dmId = 42,
                titleId = "PCSE00001", contentId = "UP0001-PCSE00001_00-0000000000000000", title = "Game \"One\"",
                phase = GuestTransferPhase.DOWNLOADED.name, bytesDone = 10, bytesTotal = 10, installPercent = 0,
                updatedAtMs = 123
            ),
            record("install:PCSE00002", phase = GuestTransferPhase.INSTALLING),
        )
        assertEquals(entries, GuestTransferLogic.decode(GuestTransferLogic.encode(entries)))
        assertEquals(emptyList<GuestTransferRecord>(), GuestTransferLogic.decode("{not json"))
        assertEquals(emptyList<GuestTransferRecord>(), GuestTransferLogic.decode(""))
        val future = """{"version":9,"extra":1,"entries":[{"key":"7","phase":"QUEUED","newField":true}]}"""
        assertEquals("7", GuestTransferLogic.decode(future).single().key)
        // An unknown phase name reads as failed instead of breaking the list.
        assertEquals(GuestTransferPhase.DOWNLOAD_FAILED, record("1").copy(phase = "NEW_PHASE").phaseValue)
    }

    @Test
    fun storeWritesAtomicallyAndOnlyOnChange() {
        val dir = Files.createTempDirectory("guest-registry").toFile()
        try {
            val file = File(dir, "registry.json")
            val store = GuestTransferStore(file)
            assertEquals(emptyList<GuestTransferRecord>(), store.read())
            store.update { it to Unit }
            assertFalse("No change must not create the file", file.exists())
            val result = store.update { (it + record("1", url = "http://a/b.pkg", dmId = 1)) to "done" }
            assertEquals("done", result)
            assertEquals(listOf("1"), store.read().map { it.key })
            store.update { list -> list.map { it.copy(title = "T") } to Unit }
            assertEquals("T", GuestTransferStore(file).read().single().title)
            val leftovers = dir.listFiles().orEmpty().map { it.name }.filter { it.endsWith(".tmp") }
            assertTrue("Temp files left: $leftovers", leftovers.isEmpty())
        } finally {
            dir.deleteRecursively()
        }
    }

    @Test
    fun urlFileNamesAreSanitised() {
        assertEquals(
            "UP0001-PCSE00001_00-ABCDEF.pkg",
            GuestTransferLogic.fileNameFor("http://zeus.dl.playstation.net/cdn/UP0001/PCSE00001_00/UP0001-PCSE00001_00-ABCDEF.pkg?product=0001&x=y#f")
        )
        assertEquals("my_game__1_.pkg", GuestTransferLogic.fileNameFor("https://h/dir/my%20game%20(1).PKG"))
        assertEquals("file.bin.pkg", GuestTransferLogic.fileNameFor("https://h/file.bin"))
        assertEquals("_.._etc_passwd.pkg", GuestTransferLogic.fileNameFor("https://h/..%2F..%2Fetc%2Fpasswd"))
        val hashed = GuestTransferLogic.fileNameFor("https://h/")
        assertEquals(GuestTransferLogic.sha1Hex("https://h/") + ".pkg", hashed)
        assertEquals(GuestTransferLogic.sha1Hex("https://h/%E4%B8%AD") + ".pkg", GuestTransferLogic.fileNameFor("https://h/%E4%B8%AD"))
        assertEquals(84, GuestTransferLogic.fileNameFor("https://h/" + "a".repeat(300)).length)
        listOf("https://h/a b", "http://x/%00%2F..", "https://h/..").forEach { url ->
            val name = GuestTransferLogic.fileNameFor(url)
            assertTrue(name, name.matches(Regex("[A-Za-z0-9_-][A-Za-z0-9._-]*\\.pkg")))
        }
    }

    @Test
    fun uniqueFileNameAvoidsTakenNames() {
        val url = "http://h/a.pkg"
        assertEquals("a.pkg", GuestTransferLogic.uniqueFileName(url) { false })
        val hash = GuestTransferLogic.sha1Hex(url).take(8)
        assertEquals("a-$hash.pkg", GuestTransferLogic.uniqueFileName(url) { it == "a.pkg" })
        assertEquals("a-$hash-2.pkg", GuestTransferLogic.uniqueFileName(url) { it == "a.pkg" || it == "a-$hash.pkg" })
    }

    @Test
    fun headerLinesAreParsedAndRangeIsNeverReplayed() {
        val headers = GuestTransferLogic.parseHeaderLines(
            "User-Agent: libhttp/3.65 (PS Vita)\r\nCookie: a=b; c=d\nRange: bytes=0-\n" +
                "Host: zeus\n\nbroken line\n: novalue\nAuthorization: Basic x:y\nX-Empty:\nBad Name: v\n"
        )
        assertEquals(
            listOf(
                "User-Agent" to "libhttp/3.65 (PS Vita)",
                "Cookie" to "a=b; c=d",
                "Authorization" to "Basic x:y",
                "X-Empty" to "",
            ),
            headers
        )
        assertEquals(emptyList<Pair<String, String>>(), GuestTransferLogic.parseHeaderLines("range: bytes=5-"))
    }

    @Test
    fun downloadManagerStatusMapsToPhases() {
        assertEquals(GuestTransferPhase.QUEUED, GuestTransferLogic.phaseForStatus(STATUS_PENDING))
        assertEquals(GuestTransferPhase.DOWNLOADING, GuestTransferLogic.phaseForStatus(STATUS_RUNNING))
        assertEquals(GuestTransferPhase.PAUSED, GuestTransferLogic.phaseForStatus(STATUS_PAUSED))
        assertEquals(GuestTransferPhase.DOWNLOADED, GuestTransferLogic.phaseForStatus(STATUS_SUCCESSFUL))
        assertEquals(GuestTransferPhase.DOWNLOAD_FAILED, GuestTransferLogic.phaseForStatus(STATUS_FAILED))
        assertEquals(GuestTransferPhase.DOWNLOAD_FAILED, GuestTransferLogic.phaseForStatus(0))
    }

    @Test
    fun snapshotMergesLiveRowsAndKeepsStoredTerminalState() {
        val entries = listOf(
            record("1", dmId = 1, updatedAtMs = 10),
            record("2", dmId = 2, updatedAtMs = 30),
            record("3", dmId = 3, updatedAtMs = 20),
            record("4", dmId = 4, phase = GuestTransferPhase.DOWNLOADED, updatedAtMs = 5)
                .copy(bytesDone = 500, bytesTotal = 500),
            record("install:X", phase = GuestTransferPhase.INSTALLING, updatedAtMs = 1).copy(installPercent = 40),
        )
        val rows = mapOf(
            1L to DownloadRow(STATUS_RUNNING, 100, 1000, 0),
            3L to DownloadRow(STATUS_SUCCESSFUL, 1000, 1000, 0),
            // A consumed entry ignores a stale row.
            4L to DownloadRow(STATUS_FAILED, 0, -1, 1),
        )
        val transfers = GuestTransferLogic.toTransfers(entries, rows)
        assertEquals(listOf("2", "3", "1", "4", "install:X"), transfers.map { it.key })
        val byKey = transfers.associateBy { it.key }
        assertEquals(GuestTransferPhase.DOWNLOADING, byKey.getValue("1").phase)
        assertEquals(100L, byKey.getValue("1").bytesDone)
        assertEquals(1000L, byKey.getValue("1").bytesTotal)
        // Row gone (user removed it in the system UI).
        assertEquals(GuestTransferPhase.DOWNLOAD_FAILED, byKey.getValue("2").phase)
        // Finished in DownloadManager but not yet read to the end by the guest.
        assertEquals(GuestTransferPhase.DOWNLOADING, byKey.getValue("3").phase)
        assertEquals(GuestTransferPhase.DOWNLOADED, byKey.getValue("4").phase)
        assertEquals(500L, byKey.getValue("4").bytesDone)
        assertEquals(40, byKey.getValue("install:X").installPercent)
    }

    @Test
    fun reuseOnlyContinuableDownloadsOfTheSameUrl() {
        val url = "http://h/a.pkg"
        val entries = listOf(
            record("1", url = url, dmId = 1, updatedAtMs = 1, filePath = "/f/1"),
            record("2", url = url, dmId = 2, updatedAtMs = 2, filePath = "/f/2"),
            record("3", url = "http://h/other.pkg", dmId = 3, updatedAtMs = 3),
            record("4", url = url, dmId = 4, phase = GuestTransferPhase.DOWNLOADED, updatedAtMs = 4),
        )
        val running = mapOf(1L to DownloadRow(STATUS_RUNNING, 1, 2, 0), 3L to DownloadRow(STATUS_RUNNING, 1, 2, 0))
        assertEquals("1", GuestTransferLogic.findReusable(entries, url, running) { true }?.key)
        val both = running + (2L to DownloadRow(STATUS_PAUSED, 1, 2, 1))
        assertEquals("2", GuestTransferLogic.findReusable(entries, url, both) { true }?.key)
        val failed = mapOf(1L to DownloadRow(STATUS_FAILED, 0, -1, 404), 2L to DownloadRow(STATUS_FAILED, 0, -1, 404))
        assertNull(GuestTransferLogic.findReusable(entries, url, failed) { true })
        val done = mapOf(2L to DownloadRow(STATUS_SUCCESSFUL, 2, 2, 0))
        assertEquals("2", GuestTransferLogic.findReusable(entries, url, done) { it == "/f/2" }?.key)
        assertNull(GuestTransferLogic.findReusable(entries, url, done) { false })
        // Consumed (DOWNLOADED) entries and missing rows never come back.
        assertNull(GuestTransferLogic.findReusable(entries, url, mapOf(4L to DownloadRow(STATUS_SUCCESSFUL, 2, 2, 0))) { true })
        assertNull(GuestTransferLogic.findReusable(entries, url, emptyMap()) { true })
    }

    @Test
    fun installStateMatchesByContentIdThenTitleId() {
        val entries = listOf(
            record("1", dmId = 1, titleId = "PCSE00001", contentId = "UP0001-PCSE00001_00-A", updatedAtMs = 1),
            record("2", dmId = 2, titleId = "PCSE00001", contentId = "UP0001-PCSE00001_00-B", updatedAtMs = 2),
            record("3", dmId = 3, titleId = "PCSE00009", updatedAtMs = 3),
        )
        assertEquals("1", GuestTransferLogic.matchInstall(entries, "PCSE00001", "up0001-pcse00001_00-a")?.key)
        assertEquals("2", GuestTransferLogic.matchInstall(entries, "PCSE00001", "")?.key)
        assertEquals("2", GuestTransferLogic.matchInstall(entries, "pcse00001", "UNKNOWN")?.key)
        assertNull(GuestTransferLogic.matchInstall(entries, "", ""))

        val started = GuestTransferLogic.applyInstallState(entries, "PCSE00009", "UP9-PCSE00009_00-C", "Nine", 0, 0, 10)
        val nine = started.single { it.key == "3" }
        assertEquals(GuestTransferPhase.INSTALLING, nine.phaseValue)
        assertEquals("UP9-PCSE00009_00-C", nine.contentId)
        assertEquals("Nine", nine.title)
        assertEquals(10L, nine.updatedAtMs)
        val progress = GuestTransferLogic.applyInstallState(started, "", "UP9-PCSE00009_00-C", "", 1, 140, 11)
        assertEquals(100, progress.single { it.key == "3" }.installPercent)
        assertEquals("Nine", progress.single { it.key == "3" }.title)
        val done = GuestTransferLogic.applyInstallState(progress, "PCSE00009", "", "", 2, 0, 12)
        assertEquals(GuestTransferPhase.INSTALLED, done.single { it.key == "3" }.phaseValue)
        assertEquals(100, done.single { it.key == "3" }.installPercent)
        val failed = GuestTransferLogic.applyInstallState(entries, "PCSE00001", "UP0001-PCSE00001_00-B", "", 3, 50, 13)
        assertEquals(GuestTransferPhase.INSTALL_FAILED, failed.single { it.key == "2" }.phaseValue)

        // No download: a new install entry keyed by contentId, else titleId.
        val folder = GuestTransferLogic.applyInstallState(entries, "PCSE00077", "UP7-PCSE00077_00-D", "", 0, 0, 20)
        assertEquals("install:UP7-PCSE00077_00-D", folder.first().key)
        assertEquals(-1L, folder.first().dmId)
        assertEquals(4, folder.size)
        assertEquals("install:PCSE00078", GuestTransferLogic.applyInstallState(entries, "PCSE00078", "", "", 1, 5, 21).first().key)
        assertEquals(GuestTransferPhase.INSTALL_FAILED, GuestTransferLogic.installPhase(7))
    }

    @Test
    fun pruneKeepsActiveEntriesAndDropsOldestFinished() {
        val finished = (0 until 60).map { record("f$it", phase = GuestTransferPhase.INSTALLED, updatedAtMs = it.toLong()) }
        val active = record("a", dmId = 1, updatedAtMs = 0)
        val pruned = GuestTransferLogic.prune(finished + active)
        assertEquals(50, pruned.size)
        assertTrue(pruned.any { it.key == "a" })
        assertFalse(pruned.any { it.key == "f0" })
        assertTrue(pruned.any { it.key == "f59" })
    }

    @Test
    fun prefixLengthsBecomeDottedNetmasks() {
        assertEquals("255.255.255.0", HostNetworkState.netmaskFor(24))
        assertEquals("255.255.240.0", HostNetworkState.netmaskFor(20))
        assertEquals("255.255.255.255", HostNetworkState.netmaskFor(32))
        assertEquals("0.0.0.0", HostNetworkState.netmaskFor(0))
        assertEquals("255.255.255.252", HostNetworkState.netmaskFor(30))
    }

    @Test
    fun systemTasksAreInstalledOnceTheirPackageIsComplete() {
        val system = { key: String, dmId: Long, phase: GuestTransferPhase ->
            record(key, url = "http://x/$key.pkg", dmId = dmId, phase = phase, filePath = "/d/$key.pkg")
                .copy(bgdlId = dmId.toInt(), bgdlDir = "/bgdl/$key", bgdlType = GuestTransferLogic.BGDL_TYPE_GAME)
        }
        val entries = listOf(
            system("1", 1, GuestTransferPhase.DOWNLOADING), // finished row -> install
            system("2", 2, GuestTransferPhase.DOWNLOADING), // still running
            system("3", 3, GuestTransferPhase.INSTALLING), // a killed install is resumed
            system("4", 4, GuestTransferPhase.INSTALLED),
            system("5", 5, GuestTransferPhase.DOWNLOADED),
            system("6", 6, GuestTransferPhase.DOWNLOADED), // package gone
            record("7", url = "http://x/7.pkg", dmId = 7, phase = GuestTransferPhase.DOWNLOADING, filePath = "/d/7.pkg"), // streamed by the guest
        )
        val rows = mapOf(
            1L to DownloadRow(STATUS_SUCCESSFUL, 10, 10, 0),
            2L to DownloadRow(STATUS_RUNNING, 5, 10, 0),
            7L to DownloadRow(STATUS_SUCCESSFUL, 10, 10, 0),
        )
        val pending = GuestTransferLogic.pendingInstalls(entries, rows) { it != "/d/6.pkg" }.map { it.key }
        assertEquals(listOf("1", "3", "5"), pending)

        // the UI sees a complete system download as DOWNLOADED, a guest-streamed one as still downloading
        val transfers = GuestTransferLogic.toTransfers(entries, rows).associateBy { it.key }
        assertEquals(GuestTransferPhase.DOWNLOADED, transfers.getValue("1").phase)
        assertEquals(GuestTransferPhase.DOWNLOADING, transfers.getValue("7").phase)

        val failed = system("8", 8, GuestTransferPhase.INSTALL_FAILED)
        assertTrue(GuestTransferLogic.toTransfers(listOf(failed), emptyMap()).single().retryable)
        assertFalse(GuestTransferLogic.toTransfers(listOf(record("9", phase = GuestTransferPhase.INSTALL_FAILED)), emptyMap()).single().retryable)

        assertTrue(GuestTransferLogic.isInstallableType(0x16))
        assertTrue(GuestTransferLogic.isInstallableType(0x17))
        assertTrue(GuestTransferLogic.isInstallableType(0x0C))
        assertFalse(GuestTransferLogic.isInstallableType(0x06))
        assertFalse(GuestTransferLogic.isInstallableType(0x00))

        // a refused (not PS Vita) task is listed as a failed download that says why, never retried or installed
        val refused = record("unsupported:3-1", phase = GuestTransferPhase.DOWNLOAD_FAILED).copy(unsupported = true, bgdlType = 0x16)
        val shown = GuestTransferLogic.toTransfers(listOf(refused), emptyMap()).single()
        assertTrue(shown.unsupported)
        assertFalse(shown.retryable)
        assertTrue(GuestTransferLogic.pendingInstalls(listOf(refused), emptyMap()) { true }.isEmpty())
    }

    @Test
    fun rateMeterSmoothsSpeedAndEstimatesTimeLeft() {
        val meter = TransferRateMeter()
        assertEquals(-1L to -1L, meter.update("a", 0, 10_000_000, 0))
        // samples closer than MIN_SAMPLE_MS keep the previous estimate
        assertEquals(-1L to -1L, meter.update("a", 100_000, 10_000_000, 100))
        val (first, eta) = meter.update("a", 1_000_000, 10_000_000, 1_000)
        assertEquals(1_000_000L, first)
        assertEquals(9L, eta)
        // a burst moves the average only by ALPHA
        val (second, _) = meter.update("a", 4_000_000, 10_000_000, 2_000)
        assertEquals((1_000_000 + 0.3 * (3_000_000 - 1_000_000)).toLong(), second)
        // a restarted download (fewer bytes) starts over
        assertEquals(-1L to -1L, meter.update("a", 0, 10_000_000, 3_000))
        meter.retain(emptySet())
        assertEquals(-1L to -1L, meter.update("a", 5, 10, 4_000))
    }

    @Test
    fun packageIconIsReadFromAPartialPackage() {
        val png = byteArrayOf(0x89.toByte(), 'P'.code.toByte(), 'N'.code.toByte(), 'G'.code.toByte(), 13, 10, 26, 10) + ByteArray(40) { it.toByte() }
        val pkg = SyntheticPkg.build(listOf("sce_sys/param.sfo" to ByteArray(32), "sce_sys/icon0.png" to png, "eboot.bin" to ByteArray(4096)))
        val dir = Files.createTempDirectory("pkgicon").toFile()
        try {
            val file = File(dir, "a.pkg").apply { writeBytes(pkg.bytes) }
            val out = File(dir, "icon.png")
            // the header and table alone are not enough
            assertFalse(PackageIconExtractor.extract(file, pkg.iconEnd - 1, out))
            assertTrue(PackageIconExtractor.extract(file, pkg.iconEnd, out))
            assertTrue(out.readBytes().contentEquals(png))
            // not a package
            val other = File(dir, "b.pkg").apply { writeBytes(ByteArray(4096)) }
            assertFalse(PackageIconExtractor.extract(other, 4096, File(dir, "b.png")))
        } finally {
            dir.deleteRecursively()
        }
    }
}

/** A minimal Vita PKG (key type 2) with the layout the native installer and the icon reader expect. */
private object SyntheticPkg {
    class Built(val bytes: ByteArray, val iconEnd: Long)

    private val key = "e31a70c9ce1dd72bf3c0622963f2eccb".chunked(2).map { it.toInt(16).toByte() }.toByteArray()

    fun build(items: List<Pair<String, ByteArray>>): Built {
        val iv = ByteArray(16) { (it * 7 + 3).toByte() }
        val dataOffset = 0x400L
        val tableSize = items.size * 32
        // data area: table, names, contents (16-byte aligned)
        val data = java.io.ByteArrayOutputStream()
        val table = java.nio.ByteBuffer.allocate(tableSize)
        var cursor = align(tableSize.toLong())
        val names = ArrayList<Pair<Long, ByteArray>>()
        val contents = ArrayList<Pair<Long, ByteArray>>()
        for ((name, content) in items) {
            val nameBytes = name.toByteArray()
            names += cursor to nameBytes
            val nameOffset = cursor
            cursor = align(cursor + nameBytes.size)
            contents += cursor to content
            table.putInt(nameOffset.toInt()).putInt(nameBytes.size).putLong(cursor).putLong(content.size.toLong()).putInt(3).putInt(0)
            cursor = align(cursor + content.size)
        }
        val plain = ByteArray(cursor.toInt())
        System.arraycopy(table.array(), 0, plain, 0, tableSize)
        names.forEach { (at, b) -> System.arraycopy(b, 0, plain, at.toInt(), b.size) }
        contents.forEach { (at, b) -> System.arraycopy(b, 0, plain, at.toInt(), b.size) }
        data.write(plain)
        val mainKey = javax.crypto.Cipher.getInstance("AES/ECB/NoPadding").run {
            init(javax.crypto.Cipher.ENCRYPT_MODE, javax.crypto.spec.SecretKeySpec(key, "AES")); doFinal(iv)
        }
        val encrypted = javax.crypto.Cipher.getInstance("AES/CTR/NoPadding").run {
            init(javax.crypto.Cipher.ENCRYPT_MODE, javax.crypto.spec.SecretKeySpec(mainKey, "AES"), javax.crypto.spec.IvParameterSpec(iv)); doFinal(plain)
        }
        val header = java.nio.ByteBuffer.allocate(dataOffset.toInt())
        header.putInt(0, 0x7F504B47)
        header.putInt(0x08, 0x100) // info offset
        header.putInt(0x0C, 1) // info count
        header.putInt(0x14, items.size)
        header.putLong(0x20, dataOffset)
        header.putLong(0x28, plain.size.toLong())
        for (i in 0 until 16) header.put(0x70 + i, iv[i])
        header.putInt(0xE4, 2) // key type
        header.putInt(0x100, 13).putInt(0x104, 4).putInt(0x108, 0) // item table at data + 0
        val icon = contents[items.indexOfFirst { it.first == "sce_sys/icon0.png" }]
        return Built(header.array() + encrypted, dataOffset + icon.first + icon.second.size)
    }

    private fun align(value: Long) = (value + 15) / 16 * 16
}
