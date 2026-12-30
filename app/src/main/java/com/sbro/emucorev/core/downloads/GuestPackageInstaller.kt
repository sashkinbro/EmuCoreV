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

import android.app.Application
import android.app.DownloadManager
import android.app.job.JobInfo
import android.app.job.JobParameters
import android.app.job.JobScheduler
import android.app.job.JobService
import android.content.BroadcastReceiver
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.os.Build
import android.os.PersistableBundle
import android.util.Log
import androidx.work.CoroutineWorker
import androidx.work.ExistingWorkPolicy
import androidx.work.OneTimeWorkRequestBuilder
import androidx.work.WorkManager
import androidx.work.WorkerParameters
import com.sbro.emucorev.core.EmulatorStorage
import com.sbro.emucorev.core.InstallStateBus
import com.sbro.emucorev.core.VitaCoreConfigRepository
import com.sbro.emucorev.core.VitaInstallBridge
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import java.io.File

/**
 * The second half of the guest's system background downloader: a package queued with SceDownload is
 * installed by the system as soon as its download completes (as the PS Vita shell does), through the
 * same installer core as the app's own package installs. Triggered by DownloadManager's completion
 * broadcast, and reconciled whenever the app looks at its transfers, so a download that finished while
 * the app was not running is installed later.
 */
object GuestPackageInstaller {
    private const val TAG = "GuestPackageInstaller"
    private const val RECONCILE_INTERVAL_MS = 3_000L

    private const val SWEEP_WORK = "guest-download-sweep"

    @Volatile private var lastReconcileMs = 0L
    private val sweepScheduled = java.util.concurrent.atomic.AtomicBoolean(false)

    /** Schedules one install job per completed system task (main process only). */
    fun reconcile(context: Context) {
        if (!isMainProcess(context)) return
        lastReconcileMs = System.currentTimeMillis()
        scheduleSweepOnce(context)
        try {
            (GuestDownloads.pendingInstalls(context) + GuestDownloads.pendingPatchChecks(context)).forEach { entry -> schedule(context, entry.key) }
        } catch (error: Throwable) {
            Log.w(TAG, "reconcile failed", error)
        }
    }

    /** [reconcile], at most every few seconds (called from the transfer pollers). */
    internal fun reconcileThrottled(context: Context) {
        if (System.currentTimeMillis() - lastReconcileMs < RECONCILE_INTERVAL_MS) return
        reconcile(context)
    }

    /**
     * The install runs as a JobScheduler job, not as in-process WorkManager work: while the user is in
     * the shell (its own process) this process is cached, and the system freezes and kills a cached
     * process, so a large package (minutes of extraction) failed halfway. A process running a job is not
     * cached. No permission involved.
     */
    private fun schedule(context: Context, key: String) {
        if (key in GuestPackageInstallJobService.running) return
        val scheduler = context.getSystemService(JobScheduler::class.java) ?: return
        val id = GuestPackageInstallJobService.jobId(key)
        // a queued or running install of the same task is not started twice
        if (scheduler.getPendingJob(id) != null) return
        val job = JobInfo.Builder(id, ComponentName(context, GuestPackageInstallJobService::class.java))
            .setExtras(PersistableBundle().apply { putString(GuestPackageInstallJobService.KEY, key) })
            .setOverrideDeadline(0)
            .build()
        if (scheduler.schedule(job) != JobScheduler.RESULT_SUCCESS) Log.w(TAG, "could not schedule the install of $key")
    }

    /** Once per process, when the install service first looks at its tasks: see [GuestDownloadCleanup]. */
    private fun scheduleSweepOnce(context: Context) {
        if (!sweepScheduled.compareAndSet(false, true)) return
        val request = OneTimeWorkRequestBuilder<GuestDownloadSweepWorker>().build()
        WorkManager.getInstance(context).enqueueUniqueWork(SWEEP_WORK, ExistingWorkPolicy.KEEP, request)
    }

    private fun isMainProcess(context: Context): Boolean {
        val name = if (Build.VERSION.SDK_INT >= 28) Application.getProcessName() else null
        return name == null || name == context.packageName
    }

    /** Installs one completed task; true when it is installed (or nothing is left to do). */
    internal suspend fun install(context: Context, key: String): Boolean = withContext(Dispatchers.IO) {
        val entry = GuestDownloads.record(context, key) ?: return@withContext true
        if (!entry.isSystemTask || entry.phaseValue == GuestTransferPhase.INSTALLED) return@withContext true
        val pkg = File(entry.filePath)
        if (!pkg.isFile) return@withContext true

        val info = runCatching { VitaInstallBridge.inspectPkg(context, pkg.absolutePath) }.getOrNull()
        val contentId = info?.contentId.orEmpty()
        val titleId = if (contentId.length >= 16) contentId.substring(7, 16) else ""
        GuestDownloads.updateRecord(context, key) {
            it.copy(
                phase = GuestTransferPhase.INSTALLING.name,
                installPercent = 0,
                contentId = contentId.ifBlank { it.contentId },
                titleId = titleId.ifBlank { it.titleId },
                bytesDone = pkg.length(),
                bytesTotal = pkg.length(),
                updatedAtMs = System.currentTimeMillis(),
            )
        }

        val installed = GuestTransferLogic.isInstallableType(entry.bgdlType) && runCatching {
            val language = VitaCoreConfigRepository(context).load().sysLang
            val license = File(entry.licensePath)
            if (entry.licensePath.isNotBlank() && license.isFile) VitaInstallBridge.installLicense(context, license.absolutePath, language)
            withInstallProgress(context, key) {
                VitaInstallBridge.installPkg(context, pkg.absolutePath, "", language)
            }
        }.onFailure { Log.w(TAG, "install of $key failed", it) }.getOrDefault(false)

        val now = System.currentTimeMillis()
        if (installed) {
            GuestDownloads.updateRecord(context, key) {
                GuestTransferLogic.installedRecord(it, now)
            }
            // the task is done with; its package goes too, but only once the installed title is verified
            // (DownloadManager deletes the file with its row)
            if (entry.bgdlDir.isNotBlank()) File(entry.bgdlDir).deleteRecursively()
            val header = PkgHeaderReader.read(pkg)
            if (header != null && InstalledContent.isComplete(EmulatorStorage.vitaRoot(context), header)) {
                GuestDownloads.removeDownload(context, entry.dmId)
                if (pkg.exists() && !pkg.delete()) Log.w(TAG, "could not delete ${pkg.name} after its install")
            } else {
                Log.w(TAG, "task ${entry.bgdlId} ($contentId): installed title not found in ux0, keeping ${pkg.name}")
            }
            InstallStateBus.notifyCompleted()
        } else {
            GuestDownloads.updateRecord(context, key) {
                it.copy(phase = GuestTransferPhase.INSTALL_FAILED.name, updatedAtMs = now)
            }
        }
        Log.i(TAG, "task ${entry.bgdlId} ($contentId) ${if (installed) "installed" else "not installed"}")
        true
    }

    /** Forwards the installer core's progress into the transfer entry, keeping any listener already set. */
    private inline fun <T> withInstallProgress(context: Context, key: String, block: () -> T): T {
        var lastWriteMs = 0L
        val previous = VitaInstallBridge.currentListener()
        VitaInstallBridge.setListener { progress ->
            previous?.onProgress(progress)
            if (progress.stage != "pkg") return@setListener
            val now = System.currentTimeMillis()
            if (now - lastWriteMs < 250L) return@setListener
            lastWriteMs = now
            val percent = progress.progress.toInt().coerceIn(0, 99)
            GuestDownloads.updateRecord(context, key) { it.copy(installPercent = percent, updatedAtMs = now) }
        }
        return try {
            block()
        } finally {
            VitaInstallBridge.setListener(previous)
        }
    }
}

/** Runs [GuestPackageInstaller.install] for one task, one install at a time (see GuestPackageInstaller.schedule). */
class GuestPackageInstallJobService : JobService() {
    override fun onStartJob(params: JobParameters): Boolean {
        val key = params.extras.getString(KEY) ?: return false
        if (!running.add(key)) return false
        scope.launch {
            try {
                installs.withLock { GuestPackageInstaller.install(applicationContext, key) }
                // not under the lock: a slow server must not hold up the other installs
                GuestGamePatches.check(applicationContext, key)
            } catch (error: Throwable) {
                Log.w("GuestPackageInstaller", "install job of $key failed", error)
            } finally {
                running.remove(key)
                jobFinished(params, false)
            }
        }
        return true
    }

    // The installer core cannot be interrupted; it finishes, and the task records its own result.
    override fun onStopJob(params: JobParameters): Boolean = false

    internal companion object {
        const val KEY = "key"
        private const val JOB_ID_BASE = 0x45430000
        private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
        private val installs = Mutex()
        val running: MutableSet<String> = java.util.concurrent.ConcurrentHashMap.newKeySet()

        fun jobId(key: String): Int = JOB_ID_BASE + (key.hashCode() and 0xFFFF)
    }
}

/** Kept for install requests WorkManager persisted before the installs moved to [GuestPackageInstallJobService]. */
class GuestPackageInstallWorker(
    appContext: Context,
    params: WorkerParameters,
) : CoroutineWorker(appContext, params) {
    override suspend fun doWork(): Result {
        GuestPackageInstaller.reconcile(applicationContext)
        return Result.success()
    }

    internal companion object {
        const val KEY = "key"
    }
}

/** Removes packages in <files>/downloads that are installed already or are partial duplicates. */
class GuestDownloadSweepWorker(
    appContext: Context,
    params: WorkerParameters,
) : CoroutineWorker(appContext, params) {
    override suspend fun doWork(): Result {
        runCatching { withContext(Dispatchers.IO) { GuestDownloadCleanup.sweep(applicationContext) } }
            .onFailure { Log.w("GuestPackageInstaller", "download sweep failed", it) }
        return Result.success()
    }
}

/** DownloadManager announces every finished download of this app; completed system tasks get installed. */
class GuestDownloadCompleteReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        if (intent.action != DownloadManager.ACTION_DOWNLOAD_COMPLETE) return
        val pending = goAsync()
        Thread {
            try {
                GuestPackageInstaller.reconcile(context.applicationContext)
            } finally {
                pending.finish()
            }
        }.start()
    }
}
