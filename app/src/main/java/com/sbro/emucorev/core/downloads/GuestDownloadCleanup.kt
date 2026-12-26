// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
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

import android.app.DownloadManager
import android.content.Context
import android.net.Uri
import android.util.Log
import com.sbro.emucorev.core.EmulatorStorage
import java.io.File
import java.io.RandomAccessFile
import java.util.Locale

/** What the unencrypted header of a .pkg says about its content. */
internal data class PkgHeaderInfo(
    val contentId: String,
    /** Info record 2: 0x15 game/update, 0x16 add-on, 0x1F theme, 0 when absent. */
    val contentType: Int,
    /** Declared size of the whole package; a shorter file is incomplete. */
    val totalSize: Long,
) {
    /** Nine-character title id of the standard content id layout (XXNNNN-TITLEID__-...), "" otherwise. */
    val titleId: String
        get() = contentId.takeIf { it.length >= 36 }?.substring(7, 16).orEmpty()
}

internal object PkgHeaderReader {
    private const val MAGIC = 0x7F504B47
    private const val HEADER_SIZE = 0xC0
    private const val MAX_INFO_RECORDS = 64

    /** Reads the header of [file] (a few hundred bytes); null when it is not a readable package header. */
    fun read(file: File): PkgHeaderInfo? = runCatching {
        RandomAccessFile(file, "r").use { raf ->
            if (raf.length() < HEADER_SIZE) return@use null
            val header = ByteArray(HEADER_SIZE).also { raf.readFully(it) }
            if (be32(header, 0) != MAGIC) return@use null
            val infoOffset = be32(header, 8).toLong() and 0xFFFFFFFFL
            val infoCount = be32(header, 0x0C).toLong() and 0xFFFFFFFFL
            val totalSize = be64(header, 0x18)
            val contentIdEnd = (0x30 until 0x60).firstOrNull { header[it] == 0.toByte() } ?: 0x60
            val contentId = String(header, 0x30, contentIdEnd - 0x30, Charsets.US_ASCII)

            var contentType = 0
            var cursor = infoOffset
            val record = ByteArray(12)
            for (i in 0 until minOf(infoCount, MAX_INFO_RECORDS.toLong()).toInt()) {
                if (cursor < 0 || cursor + record.size > raf.length()) break
                raf.seek(cursor)
                raf.readFully(record)
                val type = be32(record, 0)
                val size = be32(record, 4).toLong() and 0xFFFFFFFFL
                if (type == 2 && size >= 4) contentType = be32(record, 8)
                cursor += 8 + size
            }
            PkgHeaderInfo(contentId, contentType, totalSize)
        }
    }.getOrNull()

    private fun be32(b: ByteArray, o: Int): Int =
        ((b[o].toInt() and 0xFF) shl 24) or ((b[o + 1].toInt() and 0xFF) shl 16) or
            ((b[o + 2].toInt() and 0xFF) shl 8) or (b[o + 3].toInt() and 0xFF)

    private fun be64(b: ByteArray, o: Int): Long =
        ((be32(b, o).toLong() and 0xFFFFFFFFL) shl 32) or (be32(b, o + 4).toLong() and 0xFFFFFFFFL)
}

/**
 * Is the content of a package present in ux0 and complete? The installer builds every title in a staging
 * directory and renames it into place only after all of it is decrypted, so a title directory with its
 * param.sfo (and eboot.bin for a game) is a finished one.
 */
internal object InstalledContent {
    private const val TYPE_APP = 0x15
    private const val TYPE_DLC = 0x16
    private const val TYPE_THEME = 0x1F

    fun isComplete(vitaRoot: File, header: PkgHeaderInfo): Boolean {
        val contentId = header.contentId
        if (contentId.length < 36) return false
        val titleId = header.titleId
        if (titleId.isBlank() || titleId.any { it == '/' || it == '\\' || it == ':' } || titleId == "." || titleId == "..") return false
        val ux0 = File(vitaRoot, "ux0")
        return when (header.contentType) {
            // a game, or an update merged into it
            TYPE_APP -> {
                val app = File(ux0, "app/$titleId")
                File(app, "sce_sys/param.sfo").isFile && File(app, "eboot.bin").isFile
            }
            // ux0/addcont/<title id>/<content id without the 20-character prefix>
            TYPE_DLC -> nonEmptyDirectory(File(ux0, "addcont/$titleId/${contentId.substring(20)}"))
            TYPE_THEME -> nonEmptyDirectory(File(ux0, "theme/$contentId"))
            else -> false
        }
    }

    private fun nonEmptyDirectory(dir: File): Boolean = dir.isDirectory && !dir.list().isNullOrEmpty()
}

/**
 * Keeps <files>/downloads from filling up with packages nobody will install again. A package is deleted when
 * its title is verified installed, or when it is an incomplete duplicate of another package of the same
 * content. A download in progress, a package waiting for its install and one whose install failed (kept so it
 * can be retried without downloading it again) are never touched.
 */
internal object GuestDownloadCleanup {
    private const val TAG = "GuestDownloadCleanup"

    /** A file written to this recently may still be a download in progress (DownloadManager rewrites it constantly). */
    const val RECENT_MS = 10L * 60_000L

    internal data class Candidate(val path: String, val length: Long, val lastModifiedMs: Long, val header: PkgHeaderInfo?)

    internal data class Deletion(val path: String, val reason: String)

    private val KEPT_PHASES = setOf(
        GuestTransferPhase.QUEUED, GuestTransferPhase.DOWNLOADING, GuestTransferPhase.PAUSED,
        GuestTransferPhase.DOWNLOADED, GuestTransferPhase.INSTALLING, GuestTransferPhase.INSTALL_FAILED,
    )

    /** Pure decision over the files of the downloads directory; [installed] answers "is this content complete in ux0". */
    fun plan(
        files: List<Candidate>,
        entries: List<GuestTransferRecord>,
        activeDownloadPaths: Set<String>,
        nowMs: Long,
        installed: (PkgHeaderInfo) -> Boolean,
    ): List<Deletion> {
        val protectedPaths = HashSet<String>()
        entries.filter { it.phaseValue in KEPT_PHASES && it.filePath.isNotBlank() }.forEach { protectedPaths += it.filePath }
        protectedPaths += activeDownloadPaths

        fun isProtected(file: Candidate) = file.path in protectedPaths || nowMs - file.lastModifiedMs < RECENT_MS
        fun isComplete(file: Candidate) = file.header != null && file.length >= file.header.totalSize

        val deletions = ArrayList<Deletion>()
        for (file in files) {
            if (isProtected(file)) continue
            val header = file.header ?: continue
            if (installed(header)) {
                deletions += Deletion(file.path, "title ${header.titleId} is installed")
                continue
            }
            if (isComplete(file)) continue
            // incomplete: only a duplicate of a package we keep anyway (complete, in use, or a longer partial) goes
            val better = files.any { other ->
                other.path != file.path && other.header?.contentId.equals(header.contentId, ignoreCase = true) &&
                    (isComplete(other) || isProtected(other) ||
                        other.length > file.length || (other.length == file.length && other.path < file.path))
            }
            if (better) deletions += Deletion(file.path, "partial duplicate of ${header.contentId}")
        }
        return deletions
    }

    /** Staging directory of an interrupted install (pkg.cpp: "<name>.pkg-<id>" and its "_dec" twin). */
    private val stagingName = Regex("""^.+\.pkg-[0-9a-fA-F-]+(_dec)?$""")

    /** Staging directories left behind by an install the process did not finish (killed, crashed), older than [minAgeMs],
     *  while no install is running. Returns the number of directories removed. */
    fun sweepStaleStaging(context: Context, minAgeMs: Long = 30 * 60 * 1000L): Int {
        val registry = GuestDownloads.registryFile(context)
        if (GuestTransferStore(registry).read().any { it.phase == GuestTransferPhase.INSTALLING.name }) return 0
        val ux0 = File(EmulatorStorage.vitaRoot(context), "ux0")
        val now = System.currentTimeMillis()
        var removed = 0
        listOf("app", "addcont", "patch", "theme").forEach { sub ->
            File(ux0, sub).listFiles { f -> f.isDirectory && stagingName.matches(f.name) }?.forEach { dir ->
                if (now - dir.lastModified() < minAgeMs) return@forEach
                if (dir.deleteRecursively()) {
                    removed++
                    Log.i(TAG, "removed stale install staging ${dir.name}")
                }
            }
        }
        return removed
    }

    /** Runs [plan] over the downloads directory and deletes what it decides; returns the number of files removed. */
    fun sweep(context: Context): Int {
        sweepStaleStaging(context)
        val registry = GuestDownloads.registryFile(context)
        val directory = registry.parentFile ?: return 0
        val files = directory.listFiles { f -> f.isFile && f.name.lowercase(Locale.ROOT).endsWith(".pkg") } ?: return 0
        if (files.isEmpty()) return 0
        val vitaRoot = EmulatorStorage.vitaRoot(context)
        val entries = GuestTransferStore(registry).read()
        val candidates = files.map { Candidate(it.absolutePath, it.length(), it.lastModified(), PkgHeaderReader.read(it)) }
        val deletions = plan(candidates, entries, activeDownloadPaths(context), System.currentTimeMillis()) {
            InstalledContent.isComplete(vitaRoot, it)
        }
        var removed = 0
        deletions.forEach { deletion ->
            val file = File(deletion.path)
            val size = file.length()
            // an entry that still points at it (finished install) loses its DownloadManager row with the file
            entries.firstOrNull { it.filePath == deletion.path && it.dmId >= 0 }?.let { GuestDownloads.removeDownload(context, it.dmId) }
            if (!file.exists() || file.delete()) {
                removed++
                Log.i(TAG, "removed ${file.name} ($size bytes): ${deletion.reason}")
            }
        }
        return removed
    }

    /** Files of downloads DownloadManager still has queued, running or paused (best effort). */
    private fun activeDownloadPaths(context: Context): Set<String> = runCatching {
        val manager = context.getSystemService(DownloadManager::class.java) ?: return@runCatching emptySet()
        val query = DownloadManager.Query().setFilterByStatus(
            DownloadManager.STATUS_PENDING or DownloadManager.STATUS_RUNNING or DownloadManager.STATUS_PAUSED
        )
        manager.query(query)?.use { cursor ->
            val column = cursor.getColumnIndex(DownloadManager.COLUMN_LOCAL_URI)
            buildSet {
                while (column >= 0 && cursor.moveToNext()) {
                    cursor.getString(column)?.let { Uri.parse(it).path }?.let { add(it) }
                }
            }
        } ?: emptySet()
    }.getOrDefault(emptySet())
}
