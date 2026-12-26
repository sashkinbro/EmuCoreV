// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.onboarding

import android.app.Application
import android.net.Uri
import android.util.Log
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.sbro.emucorev.core.EmulatorStorage
import com.sbro.emucorev.core.FirmwareDownloadException
import com.sbro.emucorev.core.FirmwareDownloader
import com.sbro.emucorev.core.FirmwareKind
import com.sbro.emucorev.core.FirmwareSource
import com.sbro.emucorev.core.FirmwareSources
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File

enum class FirmwareDownloadStatus {
    Idle,
    Running,
    Completed,
    Failed
}

data class FirmwareDownloadState(
    val status: FirmwareDownloadStatus = FirmwareDownloadStatus.Idle,
    val kind: FirmwareKind? = null,
    val progress: Float = 0f,
    val bytesDownloaded: Long = 0L,
    val totalBytes: Long = 0L,
    val resultFileUri: String? = null,
    val errorMessage: String? = null,
    /** The file arrived but failed validation (truncated / not a PUP / wrong hash), as opposed to a network error. */
    val corruptDownload: Boolean = false,
    /** The file could not be written. */
    val storageFull: Boolean = false
)

/** One download at a time, for the first setup and for the settings. */
class FirmwareDownloadViewModel(application: Application) : AndroidViewModel(application) {

    private val appContext = getApplication<Application>()
    private val _state = MutableStateFlow(FirmwareDownloadState())
    val state: StateFlow<FirmwareDownloadState> = _state.asStateFlow()

    private class Running(val downloader: FirmwareDownloader) {
        var job: Job? = null
    }

    @Volatile private var current: Running? = null

    /** Ends after the last started download has let go of its files, a cancelled one included. */
    private var lastJob: Job? = null

    fun start(kind: FirmwareKind) {
        if (_state.value.status == FirmwareDownloadStatus.Running) return
        val source = FirmwareSources.forKind(kind)
        _state.value = FirmwareDownloadState(
            status = FirmwareDownloadStatus.Running,
            kind = kind,
            totalBytes = source.sizeBytes
        )
        val previous = lastJob
        val running = Running(FirmwareDownloader())
        current = running
        running.job = viewModelScope.launch {
            // A cancelled download may still be closing its connection; both use the same files.
            previous?.join()
            try {
                val file = download(source, running)
                update(running) {
                    it.copy(
                        status = FirmwareDownloadStatus.Completed,
                        progress = 1f,
                        bytesDownloaded = file.length(),
                        totalBytes = file.length(),
                        resultFileUri = Uri.fromFile(file).toString()
                    )
                }
            } catch (error: CancellationException) {
                throw error
            } catch (error: Exception) {
                Log.e(TAG, "Firmware download failed", error)
                val reason = (error as? FirmwareDownloadException)?.reason
                update(running) {
                    it.copy(
                        status = FirmwareDownloadStatus.Failed,
                        errorMessage = error.message,
                        corruptDownload = (error as? FirmwareDownloadException)?.isCorruptDownload == true,
                        storageFull = reason == FirmwareDownloadException.Reason.STORAGE
                    )
                }
            }
        }
        lastJob = running.job
    }

    fun cancel() {
        val running = current ?: return
        current = null
        _state.value = FirmwareDownloadState()
        running.job?.cancel()
        // Closing the connection ends a read that waits for the network; it may not run on the main thread.
        Thread({ running.downloader.abort() }, "FirmwareDownloadAbort").apply { isDaemon = true; start() }
    }

    fun consumeResult() {
        current = null
        _state.value = FirmwareDownloadState()
    }

    override fun onCleared() {
        cancel()
    }

    /** Only the download on screen may change what the screen shows. */
    private fun update(running: Running, change: (FirmwareDownloadState) -> FirmwareDownloadState) {
        _state.update { if (current === running) change(it) else it }
    }

    private suspend fun download(source: FirmwareSource, running: Running): File = withContext(Dispatchers.IO) {
        val job = currentCoroutineContext()[Job]
        try {
            running.downloader.downloadWithFallbacks(
                source = source,
                directory = EmulatorStorage.firmwareDownloadDirectory(appContext),
                fallbackBranches = FirmwareSources.relayBranches(source.kind),
                isCancelled = { job?.isActive == false }
            ) { downloaded, total ->
                update(running) {
                    it.copy(
                        bytesDownloaded = downloaded,
                        totalBytes = total,
                        progress = if (total > 0) (downloaded.toFloat() / total).coerceIn(0f, 1f) else 0f
                    )
                }
            }
        } catch (error: FirmwareDownloadException) {
            if (error.reason == FirmwareDownloadException.Reason.CANCELLED) throw CancellationException("Firmware download cancelled")
            throw error
        }
    }

    private companion object {
        private const val TAG = "FirmwareDownload"
    }
}
