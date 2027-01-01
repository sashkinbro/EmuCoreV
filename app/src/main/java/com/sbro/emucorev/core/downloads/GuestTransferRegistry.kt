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

import com.sbro.emucorev.core.AtomicTextFile
import kotlinx.serialization.Serializable
import kotlinx.serialization.json.Json
import java.io.File
import java.io.RandomAccessFile
import java.net.URLDecoder
import java.security.MessageDigest
import java.util.Locale

/** One persisted transfer. Live byte counts of running downloads are never stored; they come from DownloadManager. */
@Serializable
internal data class GuestTransferRecord(
    val key: String,
    val url: String = "",
    val filePath: String = "",
    /** DownloadManager id; -1 for an install without a download. */
    val dmId: Long = -1L,
    val titleId: String = "",
    val contentId: String = "",
    val title: String = "",
    /** [GuestTransferPhase] name. */
    val phase: String = GuestTransferPhase.QUEUED.name,
    /** Final (or last known) byte counts; written on terminal transitions only. */
    val bytesDone: Long = 0L,
    val bytesTotal: Long = -1L,
    val installPercent: Int = 0,
    val updatedAtMs: Long = 0L,
    /** Task of the guest's system background downloader (SceDownload): installed by us on completion; -1 otherwise. */
    val bgdlId: Int = -1,
    /** Host path of ux0:bgdl/t/<id>, removed after the install. */
    val bgdlDir: String = "",
    /** Host path of the task's license (.rif) or "". */
    val licensePath: String = "",
    /** SceDownload package type (0x16 game, 0x17 add-on, 0x0C theme, 0x06 PSM, 0x00 PSP). */
    val bgdlType: Int = -1,
    /** The title's icon (PNG) once read from the package, "" before. */
    val iconPath: String = "",
    /** Refused before downloading: not PS Vita content. */
    val unsupported: Boolean = false,
    /** How often the update of the installed game may still be asked for; 0 when there is nothing to ask. See [GuestGamePatches]. */
    val patchChecksLeft: Int = 0,
    val patchCheckedAtMs: Long = 0L,
) {
    /** Queued with the system background downloader: the system installs it when the download completes. */
    val isSystemTask: Boolean
        get() = bgdlId >= 0

    val phaseValue: GuestTransferPhase
        get() = runCatching { GuestTransferPhase.valueOf(phase) }.getOrDefault(GuestTransferPhase.DOWNLOAD_FAILED)

    /** Its state lives in DownloadManager rather than in this record. */
    val isLiveDownload: Boolean
        get() = dmId >= 0 && phaseValue in LIVE_PHASES
}

@Serializable
internal data class GuestTransferRegistryData(
    val version: Int = 1,
    val entries: List<GuestTransferRecord> = emptyList(),
)

internal val LIVE_PHASES = setOf(GuestTransferPhase.QUEUED, GuestTransferPhase.DOWNLOADING, GuestTransferPhase.PAUSED)

/** One DownloadManager row. Status values are the raw DownloadManager.STATUS_* constants. */
internal data class DownloadRow(
    val status: Int,
    val bytesDone: Long,
    val bytesTotal: Long,
    val reason: Long,
)

internal data class DownloadRequestSpec(
    val url: String,
    val headers: List<Pair<String, String>>,
    val notificationTitle: String,
    val description: String,
    /** Relative to getExternalFilesDir(null), e.g. "downloads/x.pkg". */
    val relativePath: String,
)

/** The few DownloadManager operations the logic needs, so it runs on the host JVM. */
internal interface DownloadBackend {
    /** Returns the DownloadManager id, or -1 on failure. */
    fun enqueue(request: DownloadRequestSpec): Long
    /** Rows that still exist, keyed by id. One query for all ids. */
    fun query(ids: Collection<Long>): Map<Long, DownloadRow>
    fun remove(id: Long)
}

internal object GuestTransferLogic {
    // android.app.DownloadManager.STATUS_* (public SDK constants), copied so host tests need no Android.
    const val STATUS_PENDING = 1
    const val STATUS_RUNNING = 2
    const val STATUS_PAUSED = 4
    const val STATUS_SUCCESSFUL = 8
    const val STATUS_FAILED = 16

    const val INSTALL_KEY_PREFIX = "install:"
    private const val MAX_FILE_STEM = 80
    private const val MAX_ENTRIES = 50

    /** Hop-by-hop / transfer headers DownloadManager manages itself; Range is never replayed (DM resumes on its own). */
    private val DROPPED_HEADERS = setOf("range", "host", "content-length", "connection", "transfer-encoding", "if-range")

    private val json = Json { ignoreUnknownKeys = true; encodeDefaults = true }

    fun encode(entries: List<GuestTransferRecord>): String =
        json.encodeToString(GuestTransferRegistryData.serializer(), GuestTransferRegistryData(entries = entries))

    /** Tolerant: an unreadable registry is an empty one (the downloads themselves stay in DownloadManager). */
    fun decode(text: String): List<GuestTransferRecord> =
        if (text.isBlank()) emptyList()
        else runCatching { json.decodeFromString(GuestTransferRegistryData.serializer(), text).entries }
            .getOrDefault(emptyList())

    /** "Name: value\n" lines -> pairs; blank/malformed lines and the headers DownloadManager owns are dropped. */
    fun parseHeaderLines(raw: String): List<Pair<String, String>> =
        raw.split('\n').mapNotNull { line ->
            val trimmed = line.trimEnd('\r')
            val colon = trimmed.indexOf(':')
            if (colon <= 0) return@mapNotNull null
            val name = trimmed.substring(0, colon).trim()
            val value = trimmed.substring(colon + 1).trim()
            if (name.isEmpty() || name.any { it.isWhitespace() || it.code < 0x21 || it.code > 0x7e }) return@mapNotNull null
            if (name.lowercase(Locale.ROOT) in DROPPED_HEADERS) return@mapNotNull null
            if (value.any { it == '\r' || it == '\n' }) return@mapNotNull null
            name to value
        }

    fun sha1Hex(text: String): String =
        MessageDigest.getInstance("SHA-1").digest(text.toByteArray(Charsets.UTF_8))
            .joinToString("") { "%02x".format(it.toInt() and 0xff) }

    /** Last path segment of the URL, sanitised to [A-Za-z0-9._-], always ending in ".pkg"; sha1(url) when nothing is left. */
    fun fileNameFor(url: String): String {
        val path = url.substringBefore('#').substringBefore('?').substringAfter("://", url)
        val segment = path.substringAfterLast('/', "").let { raw ->
            runCatching { URLDecoder.decode(raw.replace("+", "%2B"), "UTF-8") }.getOrDefault(raw)
        }
        var stem = segment.map { if (it.isLetterOrDigit() && it.code < 0x80 || it == '.' || it == '-' || it == '_') it else '_' }
            .joinToString("")
            .trimStart('.')
        if (stem.lowercase(Locale.ROOT).endsWith(".pkg")) stem = stem.dropLast(4)
        stem = stem.trimEnd('.').take(MAX_FILE_STEM)
        if (stem.isBlank() || stem.all { it == '_' }) stem = sha1Hex(url)
        return "$stem.pkg"
    }

    /** [fileNameFor], made unique against names already in use (on disk or by another entry). */
    fun uniqueFileName(url: String, taken: (String) -> Boolean): String {
        val base = fileNameFor(url)
        if (!taken(base)) return base
        val stem = base.dropLast(4)
        val hash = sha1Hex(url)
        var candidate = "$stem-${hash.take(8)}.pkg"
        var counter = 2
        while (taken(candidate)) {
            candidate = "$stem-${hash.take(8)}-$counter.pkg"
            counter++
        }
        return candidate
    }

    fun phaseForStatus(status: Int): GuestTransferPhase = when (status) {
        STATUS_PENDING -> GuestTransferPhase.QUEUED
        STATUS_RUNNING -> GuestTransferPhase.DOWNLOADING
        STATUS_PAUSED -> GuestTransferPhase.PAUSED
        STATUS_SUCCESSFUL -> GuestTransferPhase.DOWNLOADED
        else -> GuestTransferPhase.DOWNLOAD_FAILED
    }

    /**
     * An earlier request for the same URL that can continue: its DownloadManager row exists and is not
     * FAILED; a finished row also needs its file. Newest first.
     */
    fun findReusable(
        entries: List<GuestTransferRecord>,
        url: String,
        rows: Map<Long, DownloadRow>,
        fileExists: (String) -> Boolean,
    ): GuestTransferRecord? = entries
        .filter { it.url == url && it.isLiveDownload }
        .sortedByDescending { it.updatedAtMs }
        .firstOrNull { entry ->
            val row = rows[entry.dmId] ?: return@firstOrNull false
            when (row.status) {
                STATUS_FAILED -> false
                STATUS_SUCCESSFUL -> fileExists(entry.filePath)
                else -> true
            }
        }

    /** The entry an install belongs to: newest by contentId, then newest by titleId. */
    fun matchInstall(entries: List<GuestTransferRecord>, titleId: String, contentId: String): GuestTransferRecord? {
        val byNewest = entries.sortedByDescending { it.updatedAtMs }
        if (contentId.isNotBlank()) {
            byNewest.firstOrNull { it.contentId.equals(contentId, ignoreCase = true) }?.let { return it }
        }
        if (titleId.isNotBlank()) {
            byNewest.firstOrNull { it.titleId.equals(titleId, ignoreCase = true) }?.let { return it }
        }
        return null
    }

    fun installKey(titleId: String, contentId: String): String =
        INSTALL_KEY_PREFIX + contentId.ifBlank { titleId }

    /** state: 0 started, 1 progress, 2 succeeded, 3 failed. */
    fun installPhase(state: Int): GuestTransferPhase = when (state) {
        0, 1 -> GuestTransferPhase.INSTALLING
        2 -> GuestTransferPhase.INSTALLED
        else -> GuestTransferPhase.INSTALL_FAILED
    }

    /** Applies an install report to the matching entry (or a new "install:" entry) and returns the new list. */
    fun applyInstallState(
        entries: List<GuestTransferRecord>,
        titleId: String,
        contentId: String,
        title: String,
        state: Int,
        percent: Int,
        nowMs: Long,
    ): List<GuestTransferRecord> {
        val phase = installPhase(state)
        val clampedPercent = when (phase) {
            GuestTransferPhase.INSTALLED -> 100
            else -> percent.coerceIn(0, 100)
        }
        val existing = matchInstall(entries, titleId, contentId)
        val base = existing ?: GuestTransferRecord(key = installKey(titleId, contentId))
        val updated = base.copy(
            titleId = titleId.ifBlank { base.titleId },
            contentId = contentId.ifBlank { base.contentId },
            title = title.ifBlank { base.title },
            phase = phase.name,
            installPercent = clampedPercent,
            updatedAtMs = nowMs,
        )
        return if (existing == null) prune(listOf(updated) + entries)
        else entries.map { if (it.key == existing.key) updated else it }
    }

    /** Merged view for the UI: live downloads take phase and bytes from DownloadManager; newest first. */
    fun toTransfers(entries: List<GuestTransferRecord>, rows: Map<Long, DownloadRow>): List<GuestTransfer> =
        entries.sortedByDescending { it.updatedAtMs }.map { entry ->
            var phase = entry.phaseValue
            var done = entry.bytesDone
            var total = entry.bytesTotal
            if (entry.isLiveDownload) {
                val row = rows[entry.dmId]
                if (row == null) {
                    phase = GuestTransferPhase.DOWNLOAD_FAILED
                } else {
                    // A finished row the guest has not read to its end yet is still its download in progress;
                    // DOWNLOADED comes from guestDownloadConsumed (and then the row and file are freed).
                    phase = phaseForStatus(row.status).let {
                        if (it == GuestTransferPhase.DOWNLOADED && !entry.isSystemTask) GuestTransferPhase.DOWNLOADING else it
                    }
                    done = row.bytesDone.coerceAtLeast(0L)
                    total = if (row.bytesTotal > 0) row.bytesTotal else entry.bytesTotal
                }
            }
            GuestTransfer(
                key = entry.key,
                titleId = entry.titleId,
                contentId = entry.contentId,
                title = entry.title,
                phase = phase,
                bytesDone = done,
                bytesTotal = total,
                installPercent = entry.installPercent,
                updatedAtMs = entry.updatedAtMs,
                retryable = entry.isSystemTask && phase == GuestTransferPhase.INSTALL_FAILED,
                iconPath = entry.iconPath,
                unsupported = entry.unsupported,
            )
        }

    // SceDownload package types the installer core takes (game, add-on, theme)
    const val BGDL_TYPE_GAME = 0x16
    const val BGDL_TYPE_ADDON = 0x17
    const val BGDL_TYPE_THEME = 0x0C

    /** Ours, never the guest's: the update that follows an installed game. */
    const val TYPE_GAME_PATCH = 0x1000

    fun isInstallableType(type: Int): Boolean =
        type == BGDL_TYPE_GAME || type == BGDL_TYPE_ADDON || type == BGDL_TYPE_THEME || type == TYPE_GAME_PATCH

    /** Free storage the install of a package of [packageBytes] needs beside the package: pkg_staging::required_bytes of the core. */
    fun installBytes(packageBytes: Long): Long = packageBytes + 64L * 1024 * 1024

    /**
     * [GuestTransfer.storageNeeded] of a package that waits for its install, is being downloaded, or could not be installed.
     * [onDisk]: what its file takes already (DownloadManager reserves the whole size when it starts). [free] 0: the storage did not say.
     */
    fun storageNeeded(phase: GuestTransferPhase, packageBytes: Long, onDisk: Long, free: Long): Long {
        val waits = phase == GuestTransferPhase.DOWNLOADING || phase == GuestTransferPhase.PAUSED || phase == GuestTransferPhase.QUEUED ||
            phase == GuestTransferPhase.DOWNLOADED || phase == GuestTransferPhase.INSTALL_FAILED
        if (!waits || packageBytes <= 0L || free <= 0L) return 0L
        val needed = (packageBytes - onDisk).coerceAtLeast(0L) + installBytes(packageBytes)
        return if (free < needed) needed else 0L
    }

    const val PATCH_CHECKS = 6
    private const val PATCH_CHECK_INTERVAL_MS = 60_000L
    private const val PATCH_CHECK_RARE_INTERVAL_MS = 600_000L

    /** A task whose package is installed; the game of a system task is followed by the question for its update. */
    fun installedRecord(entry: GuestTransferRecord, nowMs: Long): GuestTransferRecord = entry.copy(
        phase = GuestTransferPhase.INSTALLED.name,
        installPercent = 100,
        updatedAtMs = nowMs,
        patchChecksLeft = if (entry.isSystemTask && entry.bgdlType == BGDL_TYPE_GAME) PATCH_CHECKS else 0,
        patchCheckedAtMs = 0L,
    )

    fun isPatchCheckDue(entry: GuestTransferRecord, nowMs: Long): Boolean =
        entry.patchChecksLeft > 0 && entry.phaseValue == GuestTransferPhase.INSTALLED &&
            (entry.patchCheckedAtMs <= 0L || nowMs - entry.patchCheckedAtMs !in 0 until
                (if (entry.patchChecksLeft == 1) PATCH_CHECK_RARE_INTERVAL_MS else PATCH_CHECK_INTERVAL_MS))

    /** A question without a use: a server that refuses is given up in the end, a missing network ([answered] false) never, it is only asked less often. */
    fun failedPatchCheck(entry: GuestTransferRecord, answered: Boolean, nowMs: Long): GuestTransferRecord = entry.copy(
        patchChecksLeft = (entry.patchChecksLeft - 1).coerceAtLeast(if (answered) 0 else 1),
        patchCheckedAtMs = nowMs,
    )

    /** The task that downloads [patch] and puts it on the game task [game] installed. */
    fun patchRecord(game: GuestTransferRecord, patch: GamePatch, dmId: Long, filePath: String, nowMs: Long): GuestTransferRecord =
        GuestTransferRecord(
            key = dmId.toString(),
            url = patch.url,
            filePath = filePath,
            dmId = dmId,
            titleId = game.titleId,
            contentId = game.contentId,
            title = patchTitle(game, patch),
            phase = GuestTransferPhase.QUEUED.name,
            bytesTotal = patch.size,
            updatedAtMs = nowMs,
            bgdlId = game.bgdlId,
            bgdlType = TYPE_GAME_PATCH,
        )

    fun patchTitle(game: GuestTransferRecord, patch: GamePatch): String =
        "${game.title.ifBlank { patch.title }.ifBlank { game.titleId }} (${patch.version})"

    /**
     * System tasks whose package is complete and not installed yet: finished DownloadManager rows of live
     * entries, entries already marked DOWNLOADED, and installs a killed process left INSTALLING.
     */
    fun pendingInstalls(
        entries: List<GuestTransferRecord>,
        rows: Map<Long, DownloadRow>,
        runningTitleId: String = "",
        fileExists: (String) -> Boolean,
    ): List<GuestTransferRecord> = entries.filter { entry ->
        if (!entry.isSystemTask || !fileExists(entry.filePath)) return@filter false
        // the files of a game are not changed under it: its update waits until it is closed
        if (entry.bgdlType == TYPE_GAME_PATCH && entry.titleId.equals(runningTitleId, ignoreCase = true)) return@filter false
        when (entry.phaseValue) {
            GuestTransferPhase.DOWNLOADED, GuestTransferPhase.INSTALLING -> true
            in LIVE_PHASES -> rows[entry.dmId]?.status == STATUS_SUCCESSFUL
            else -> false
        }
    }

    /** Keeps the list bounded: active entries always stay, the oldest finished ones go first. */
    fun prune(entries: List<GuestTransferRecord>): List<GuestTransferRecord> {
        if (entries.size <= MAX_ENTRIES) return entries
        val active = setOf(
            GuestTransferPhase.QUEUED, GuestTransferPhase.DOWNLOADING, GuestTransferPhase.PAUSED,
            GuestTransferPhase.DOWNLOADED, GuestTransferPhase.INSTALLING
        )
        val removable = entries.filter { it.phaseValue !in active }.sortedBy { it.updatedAtMs }
            .take(entries.size - MAX_ENTRIES).map { it.key }.toSet()
        return entries.filterNot { it.key in removable }
    }
}

/**
 * Download speed and time left from successive byte counts of one transfer: an exponential moving average
 * of the rate between samples at least [MIN_SAMPLE_MS] apart, so the numbers stay readable while the
 * DownloadManager counter advances in bursts.
 */
internal class TransferRateMeter {
    private data class Sample(val bytes: Long, val atMs: Long, val rate: Double)

    private val samples = HashMap<String, Sample>()

    /** (bytes per second, seconds left), -1 where unknown. */
    @Synchronized
    fun update(key: String, bytes: Long, total: Long, nowMs: Long): Pair<Long, Long> {
        val previous = samples[key]
        val sample = when {
            previous == null || bytes < previous.bytes -> Sample(bytes, nowMs, -1.0)
            nowMs - previous.atMs < MIN_SAMPLE_MS -> previous
            else -> {
                val instant = (bytes - previous.bytes) * 1000.0 / (nowMs - previous.atMs)
                val rate = if (previous.rate < 0) instant else previous.rate + ALPHA * (instant - previous.rate)
                Sample(bytes, nowMs, rate)
            }
        }
        samples[key] = sample
        if (sample.rate <= 0.0) return -1L to -1L
        val eta = if (total > 0 && total >= bytes) Math.ceil((total - bytes) / sample.rate).toLong() else -1L
        return sample.rate.toLong() to eta
    }

    @Synchronized
    fun retain(keys: Set<String>) {
        samples.keys.retainAll(keys)
    }

    companion object {
        const val MIN_SAMPLE_MS = 500L
        const val ALPHA = 0.3
    }
}

/**
 * The registry file. Any process may read; read-modify-write runs under an in-process lock plus an
 * exclusive file lock on a sibling lock file, so writers in different processes never interleave.
 * The file is replaced atomically (temp + rename), so readers never see a partial file.
 */
internal class GuestTransferStore(private val file: File) {
    private val lockFile = File(file.parentFile, ".${file.name}.lock")

    fun read(): List<GuestTransferRecord> =
        if (!file.isFile) emptyList()
        else runCatching { GuestTransferLogic.decode(file.readText(Charsets.UTF_8)) }.getOrDefault(emptyList())

    fun <T> update(transform: (List<GuestTransferRecord>) -> Pair<List<GuestTransferRecord>, T>): T =
        synchronized(processLock) {
            file.parentFile?.mkdirs()
            val raf = runCatching { RandomAccessFile(lockFile, "rw") }.getOrNull()
            // Best effort: a filesystem without POSIX locks still gets the in-process guard.
            val lock = raf?.let { runCatching { it.channel.lock() }.getOrNull() }
            try {
                val before = read()
                val (after, result) = transform(before)
                if (after != before) AtomicTextFile.write(file, GuestTransferLogic.encode(after))
                result
            } finally {
                val _ = runCatching { lock?.release() }
                val _ = runCatching { raf?.close() }
            }
        }

    private companion object {
        val processLock = Any()
    }
}
