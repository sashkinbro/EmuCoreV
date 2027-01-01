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
import com.sbro.emucorev.core.SaveStateBridge
import java.io.File

/**
 * Guest (PS Vita app) downloads handed to the Android system DownloadManager, and the guest's
 * promoter installs. The registry file is shared by every process; live byte counts come from
 * DownloadManager queries and are never written to the file.
 */
object GuestDownloads {
    private const val TAG = "GuestDownloads"
    private const val DIRECTORY = "downloads"
    private const val PROGRESS_WRITE_INTERVAL_MS = 250L

    @Volatile private var lastProgressWriteMs = 0L

    /** Newest first. Callable from any process; one registry read plus at most one DownloadManager query. */
    fun snapshot(context: Context): List<GuestTransfer> = try {
        GuestPackageInstaller.reconcileThrottled(context)
        val entries = store(context).read()
        if (entries.isEmpty()) emptyList()
        else {
            val now = System.currentTimeMillis()
            val transfers = GuestTransferLogic.toTransfers(entries, backend(context).query(liveIds(entries)))
            rateMeter.retain(transfers.map { it.key }.toSet())
            readIcons(context, entries, transfers, now)
            transfers.map { transfer ->
                val downloading = transfer.phase == GuestTransferPhase.DOWNLOADING
                val (speed, eta) = if (downloading) rateMeter.update(transfer.key, transfer.bytesDone, transfer.bytesTotal, now) else (-1L to -1L)
                val entry = entries.firstOrNull { it.key == transfer.key }
                val file = entry?.takeIf { it.isSystemTask && !it.unsupported }?.let { File(it.filePath) }
                transfer.copy(
                    storageNeeded = if (file == null) 0L else GuestTransferLogic.storageNeeded(
                        transfer.phase, transfer.bytesTotal, file.length(), downloadsDir(context).usableSpace
                    ),
                    iconPath = transfer.iconPath.ifBlank { installedIcon(context, transfer.titleId) },
                    bytesPerSecond = speed,
                    etaSeconds = eta,
                )
            }
        }
    } catch (error: Throwable) {
        Log.w(TAG, "snapshot failed", error)
        emptyList()
    }

    private val rateMeter = TransferRateMeter()
    private val iconAttemptMs = HashMap<String, Long>()
    private const val ICON_RETRY_MS = 3_000L
    private const val ICON_MIN_BYTES = 64L * 1024

    /** Reads the icon of downloads that have none yet from the bytes already on disk (any process). */
    private fun readIcons(context: Context, entries: List<GuestTransferRecord>, transfers: List<GuestTransfer>, now: Long) {
        val bytes = transfers.associate { it.key to it.bytesDone }
        entries.filter { it.iconPath.isBlank() && it.filePath.isNotBlank() }.forEach { entry ->
            val available = bytes[entry.key] ?: return@forEach
            if (available < ICON_MIN_BYTES) return@forEach
            synchronized(iconAttemptMs) {
                if (now - (iconAttemptMs[entry.key] ?: 0L) < ICON_RETRY_MS) return@forEach
                iconAttemptMs[entry.key] = now
            }
            val pkg = File(entry.filePath)
            if (!pkg.isFile) return@forEach
            val icon = File(File(downloadsDir(context), "icons"), "${entry.key}.png")
            if (icon.isFile || PackageIconExtractor.extract(pkg, available, icon)) {
                store(context).update { list ->
                    list.map { if (it.key == entry.key) it.copy(iconPath = icon.absolutePath) else it } to Unit
                }
            }
        }
    }

    private fun installedIcon(context: Context, titleId: String): String {
        if (titleId.isBlank()) return ""
        val icon = File(com.sbro.emucorev.core.EmulatorStorage.vitaRoot(context), "ux0/app/$titleId/sce_sys/icon0.png")
        return if (icon.isFile) icon.absolutePath else ""
    }

    /** User cancel: DownloadManager.remove (deletes the partial file) and the entry goes. */
    fun cancel(context: Context, key: String) {
        try {
            val removed = store(context).update { entries ->
                val entry = entries.firstOrNull { it.key == key }
                entries.filterNot { it.key == key } to entry
            }
            if (removed != null && removed.dmId >= 0) backend(context).remove(removed.dmId)
            if (removed != null && removed.iconPath.isNotBlank()) File(removed.iconPath).delete()
            // a cancelled system task leaves the guest's queue as well
            if (removed != null && removed.bgdlDir.isNotBlank()) File(removed.bgdlDir).deleteRecursively()
        } catch (error: Throwable) {
            Log.w(TAG, "cancel failed", error)
        }
    }

    /** Removes a finished or failed entry; an active download stays (use [cancel]). */
    fun dismiss(context: Context, key: String) {
        try {
            val backend = backend(context)
            val removed = store(context).update { entries ->
                val entry = entries.firstOrNull { it.key == key } ?: return@update entries to null
                val phase = GuestTransferLogic.toTransfers(listOf(entry), backend.query(liveIds(listOf(entry))))
                    .single().phase
                val finished = phase !in setOf(
                    GuestTransferPhase.QUEUED, GuestTransferPhase.DOWNLOADING, GuestTransferPhase.PAUSED,
                    GuestTransferPhase.INSTALLING
                )
                if (finished) entries.filterNot { it.key == key } to entry else entries to null
            }
            // A failed row keeps its partial file in DownloadManager until removed.
            if (removed != null && removed.isLiveDownload) backend.remove(removed.dmId)
            if (removed != null && removed.bgdlDir.isNotBlank()) File(removed.bgdlDir).deleteRecursively()
            if (removed != null && removed.iconPath.isNotBlank()) File(removed.iconPath).delete()
            // a failed install keeps its package for a retry until the entry is dismissed
            if (removed != null && removed.isSystemTask && removed.phaseValue == GuestTransferPhase.INSTALL_FAILED) backend.remove(removed.dmId)
        } catch (error: Throwable) {
            Log.w(TAG, "dismiss failed", error)
        }
    }

    /** Install failed: try again with the package that is still on disk (system tasks only). */
    fun retryInstall(context: Context, key: String) {
        try {
            val retried = store(context).update { entries ->
                val entry = entries.firstOrNull { it.key == key }
                if (entry == null || !entry.isSystemTask || entry.phaseValue != GuestTransferPhase.INSTALL_FAILED ||
                    !File(entry.filePath).isFile
                ) return@update entries to false
                val ready = entry.copy(phase = GuestTransferPhase.DOWNLOADED.name, installPercent = 0, updatedAtMs = System.currentTimeMillis())
                entries.map { if (it.key == key) ready else it } to true
            }
            if (retried) GuestPackageInstaller.reconcile(context)
        } catch (error: Throwable) {
            Log.w(TAG, "retryInstall failed", error)
        }
    }

    /** True when the entry is a system task whose install failed and whose package is still there. */
    fun canRetryInstall(context: Context, key: String): Boolean = try {
        store(context).read().firstOrNull { it.key == key }?.let {
            it.isSystemTask && it.phaseValue == GuestTransferPhase.INSTALL_FAILED && File(it.filePath).isFile
        } ?: false
    } catch (_: Throwable) {
        false
    }

    /** <getExternalFilesDir(null)>/downloads/registry.json */
    fun registryFile(context: Context): File = File(downloadsDir(context), "registry.json")

    /** See Emulator.guestDownloadOpen. Returns "<dmId>|<absolute path>" or "". */
    internal fun open(
        context: Context,
        url: String,
        requestHeaders: String,
        title: String,
        titleId: String,
        contentId: String,
        totalBytes: Long,
    ): String {
        if (!url.startsWith("http://", ignoreCase = true) && !url.startsWith("https://", ignoreCase = true)) return ""
        val directory = downloadsDir(context)
        directory.mkdirs()
        val backend = backend(context)
        val now = System.currentTimeMillis()
        return store(context).update { entries ->
            val candidates = entries.filter { it.url == url && it.isLiveDownload }
            val rows = if (candidates.isEmpty()) emptyMap() else backend.query(candidates.map { it.dmId })
            val reusable = GuestTransferLogic.findReusable(entries, url, rows) { File(it).isFile }
            if (reusable != null) {
                val merged = reusable.copy(
                    titleId = titleId.ifBlank { reusable.titleId },
                    contentId = contentId.ifBlank { reusable.contentId },
                    title = title.ifBlank { reusable.title },
                    bytesTotal = if (totalBytes > 0) totalBytes else reusable.bytesTotal,
                    updatedAtMs = now,
                )
                return@update entries.map { if (it.key == reusable.key) merged else it } to
                    "${reusable.dmId}|${reusable.filePath}"
            }
            val usedNames = entries.map { File(it.filePath).name }.toSet()
            val name = GuestTransferLogic.uniqueFileName(url) { it in usedNames || File(directory, it).exists() }
            val file = File(directory, name)
            val notificationTitle = title.ifBlank { titleId }.ifBlank { name }
            val dmId = backend.enqueue(
                DownloadRequestSpec(
                    url = url,
                    headers = GuestTransferLogic.parseHeaderLines(requestHeaders),
                    notificationTitle = notificationTitle,
                    description = contentId.ifBlank { titleId },
                    relativePath = "$DIRECTORY/$name",
                )
            )
            if (dmId < 0) return@update entries to ""
            val record = GuestTransferRecord(
                key = dmId.toString(),
                url = url,
                filePath = file.absolutePath,
                dmId = dmId,
                titleId = titleId,
                contentId = contentId,
                title = title,
                phase = GuestTransferPhase.QUEUED.name,
                bytesTotal = if (totalBytes > 0) totalBytes else -1L,
                updatedAtMs = now,
            )
            GuestTransferLogic.prune(listOf(record) + entries) to "$dmId|${file.absolutePath}"
        }
    }

    /**
     * See Emulator.guestBackgroundDownload: a package queued with the guest's system background downloader.
     * The download runs in DownloadManager; [GuestPackageInstaller] installs it when it completes.
     */
    internal fun backgroundDownload(
        context: Context,
        url: String,
        title: String,
        licensePath: String,
        type: Int,
        bgdlId: Int,
        bgdlDir: String,
        unsupported: Boolean = false,
    ): Boolean {
        if (unsupported) {
            // refused by the system downloader: listed so the user sees why nothing downloads
            val now = System.currentTimeMillis()
            store(context).update { entries ->
                val record = GuestTransferRecord(
                    key = "unsupported:$bgdlId-$now",
                    url = url,
                    title = title,
                    phase = GuestTransferPhase.DOWNLOAD_FAILED.name,
                    updatedAtMs = now,
                    bgdlType = type,
                    unsupported = true,
                )
                GuestTransferLogic.prune(listOf(record) + entries) to Unit
            }
            return true
        }
        if (!url.startsWith("http://", ignoreCase = true) && !url.startsWith("https://", ignoreCase = true)) return false
        val directory = downloadsDir(context)
        directory.mkdirs()
        val backend = backend(context)
        val now = System.currentTimeMillis()
        return store(context).update { entries ->
            val candidates = entries.filter { it.url == url && it.isLiveDownload }
            val rows = if (candidates.isEmpty()) emptyMap() else backend.query(candidates.map { it.dmId })
            val reusable = GuestTransferLogic.findReusable(entries, url, rows) { File(it).isFile }
            if (reusable != null) {
                val merged = reusable.copy(
                    title = title.ifBlank { reusable.title },
                    bgdlId = bgdlId,
                    bgdlDir = bgdlDir,
                    licensePath = licensePath,
                    bgdlType = type,
                    updatedAtMs = now,
                )
                return@update entries.map { if (it.key == reusable.key) merged else it } to true
            }
            val usedNames = entries.map { File(it.filePath).name }.toSet()
            val name = GuestTransferLogic.uniqueFileName(url) { it in usedNames || File(directory, it).exists() }
            val file = File(directory, name)
            val dmId = backend.enqueue(
                DownloadRequestSpec(
                    url = url,
                    headers = emptyList(),
                    notificationTitle = title.ifBlank { name },
                    description = "",
                    relativePath = "$DIRECTORY/$name",
                )
            )
            if (dmId < 0) return@update entries to false
            val record = GuestTransferRecord(
                key = dmId.toString(),
                url = url,
                filePath = file.absolutePath,
                dmId = dmId,
                title = title,
                phase = GuestTransferPhase.QUEUED.name,
                updatedAtMs = now,
                bgdlId = bgdlId,
                bgdlDir = bgdlDir,
                licensePath = licensePath,
                bgdlType = type,
            )
            GuestTransferLogic.prune(listOf(record) + entries) to true
        }
    }

    /** The update [patch] of the game that task [game] installed, as a system task of its own; false when it could not be queued. */
    internal fun downloadPatch(context: Context, game: GuestTransferRecord, patch: GamePatch): Boolean {
        val directory = downloadsDir(context)
        directory.mkdirs()
        val backend = backend(context)
        return store(context).update { entries ->
            // asked twice, or queued by the user already
            if (entries.any { it.url == patch.url && it.phaseValue !in setOf(GuestTransferPhase.DOWNLOAD_FAILED, GuestTransferPhase.INSTALLED) }) {
                return@update entries to true
            }
            val usedNames = entries.map { File(it.filePath).name }.toSet()
            val name = GuestTransferLogic.uniqueFileName(patch.url) { it in usedNames || File(directory, it).exists() }
            val dmId = backend.enqueue(
                DownloadRequestSpec(
                    url = patch.url,
                    headers = emptyList(),
                    notificationTitle = GuestTransferLogic.patchTitle(game, patch),
                    description = "",
                    relativePath = "$DIRECTORY/$name",
                )
            )
            if (dmId < 0) return@update entries to false
            val record = GuestTransferLogic.patchRecord(game, patch, dmId, File(directory, name).absolutePath, System.currentTimeMillis())
            GuestTransferLogic.prune(listOf(record) + entries) to true
        }
    }

    /** Installed games whose update has not been asked for yet (or could not be). */
    internal fun pendingPatchChecks(context: Context): List<GuestTransferRecord> {
        val now = System.currentTimeMillis()
        return store(context).read().filter { GuestTransferLogic.isPatchCheckDue(it, now) }
    }

    /** System tasks ready to install (package complete); one registry read plus one DownloadManager query. */
    internal fun pendingInstalls(context: Context): List<GuestTransferRecord> {
        val entries = store(context).read()
        if (entries.none { it.isSystemTask }) return emptyList()
        val rows = backend(context).query(liveIds(entries.filter { it.isSystemTask }))
        return GuestTransferLogic.pendingInstalls(entries, rows, SaveStateBridge.runningTitleId()) { File(it).isFile }
    }

    internal fun record(context: Context, key: String): GuestTransferRecord? =
        store(context).read().firstOrNull { it.key == key }

    internal fun updateRecord(context: Context, key: String, transform: (GuestTransferRecord) -> GuestTransferRecord) {
        store(context).update { entries ->
            entries.map { if (it.key == key) transform(it) else it } to Unit
        }
    }

    internal fun removeDownload(context: Context, dmId: Long) {
        if (dmId >= 0) backend(context).remove(dmId)
    }

    /** [status, bytesDone, bytesTotal, reason]; a missing row reads as FAILED. One DownloadManager query. */
    internal fun query(context: Context, dmId: Long): LongArray {
        val row = backend(context).query(listOf(dmId))[dmId]
            ?: return longArrayOf(GuestTransferLogic.STATUS_FAILED.toLong(), 0L, -1L, -1L)
        return longArrayOf(row.status.toLong(), row.bytesDone, row.bytesTotal, row.reason)
    }

    /** The guest read the whole body: entry -> DOWNLOADED (kept), the DownloadManager row and file are freed. */
    internal fun consumed(context: Context, dmId: Long) {
        val backend = backend(context)
        val row = backend.query(listOf(dmId))[dmId]
        store(context).update { entries ->
            entries.map { entry ->
                if (entry.dmId != dmId) entry
                else {
                    val total = row?.bytesTotal?.takeIf { it > 0 } ?: entry.bytesTotal
                    entry.copy(
                        phase = GuestTransferPhase.DOWNLOADED.name,
                        bytesDone = row?.bytesDone ?: total.coerceAtLeast(0L),
                        bytesTotal = total,
                        updatedAtMs = System.currentTimeMillis(),
                    )
                }
            } to Unit
        }
        backend.remove(dmId)
    }

    /** state: 0 started, 1 progress, 2 succeeded, 3 failed. Progress writes are throttled. */
    internal fun installState(
        context: Context,
        titleId: String,
        contentId: String,
        title: String,
        state: Int,
        percent: Int,
    ) {
        val now = System.currentTimeMillis()
        if (state == 1 && percent < 100 && now - lastProgressWriteMs < PROGRESS_WRITE_INTERVAL_MS) return
        lastProgressWriteMs = now
        store(context).update { entries ->
            GuestTransferLogic.applyInstallState(entries, titleId, contentId, title, state, percent, now) to Unit
        }
    }

    private fun liveIds(entries: List<GuestTransferRecord>): List<Long> =
        entries.filter { it.isLiveDownload }.map { it.dmId }

    private fun downloadsDir(context: Context): File {
        val root = context.getExternalFilesDir(null) ?: File(context.filesDir, "external")
        return File(root, DIRECTORY)
    }

    private fun store(context: Context) = GuestTransferStore(registryFile(context))

    private fun backend(context: Context): DownloadBackend = AndroidDownloadBackend(context.applicationContext ?: context)
}

/** DownloadManager behind [DownloadBackend]. */
internal class AndroidDownloadBackend(private val context: Context) : DownloadBackend {
    private val manager: DownloadManager? = context.getSystemService(DownloadManager::class.java)

    override fun enqueue(request: DownloadRequestSpec): Long {
        val manager = manager ?: return -1L
        return try {
            val dmRequest = DownloadManager.Request(Uri.parse(request.url))
                .setTitle(request.notificationTitle)
                .setDescription(request.description)
                .setNotificationVisibility(DownloadManager.Request.VISIBILITY_VISIBLE)
                .setAllowedOverMetered(true)
                .setAllowedOverRoaming(true)
                .setDestinationInExternalFilesDir(context, null, request.relativePath)
            request.headers.forEach { (name, value) -> dmRequest.addRequestHeader(name, value) }
            manager.enqueue(dmRequest)
        } catch (error: Throwable) {
            Log.w("GuestDownloads", "enqueue failed", error)
            -1L
        }
    }

    override fun query(ids: Collection<Long>): Map<Long, DownloadRow> {
        val manager = manager ?: return emptyMap()
        if (ids.isEmpty()) return emptyMap()
        val cursor = manager.query(DownloadManager.Query().setFilterById(*ids.toLongArray())) ?: return emptyMap()
        return cursor.use {
            val idColumn = it.getColumnIndexOrThrow(DownloadManager.COLUMN_ID)
            val statusColumn = it.getColumnIndexOrThrow(DownloadManager.COLUMN_STATUS)
            val doneColumn = it.getColumnIndexOrThrow(DownloadManager.COLUMN_BYTES_DOWNLOADED_SO_FAR)
            val totalColumn = it.getColumnIndexOrThrow(DownloadManager.COLUMN_TOTAL_SIZE_BYTES)
            val reasonColumn = it.getColumnIndexOrThrow(DownloadManager.COLUMN_REASON)
            buildMap {
                while (it.moveToNext()) {
                    put(
                        it.getLong(idColumn),
                        DownloadRow(
                            status = it.getInt(statusColumn),
                            bytesDone = it.getLong(doneColumn),
                            bytesTotal = it.getLong(totalColumn),
                            reason = it.getLong(reasonColumn),
                        )
                    )
                }
            }
        }
    }

    override fun remove(id: Long) {
        try {
            manager?.remove(id)
        } catch (error: Throwable) {
            Log.w("GuestDownloads", "remove failed", error)
        }
    }
}
