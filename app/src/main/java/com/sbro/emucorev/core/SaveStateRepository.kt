// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import android.content.Context
import android.util.Log
import java.io.File
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.concurrent.CancellationException
import java.util.concurrent.locks.ReentrantLock
import kotlin.concurrent.withLock

data class SaveStateSlot(
    val slot: Int,
    val exists: Boolean,
    val statePath: String?,
    val thumbnailPath: String?,
    val sizeBytes: Long,
    val timestamp: Long,
    val sessionMatch: Boolean,
    val engineVersion: Int,
    // Written by an engine version this build cannot interpret: never loadable, only deletable.
    val unsupported: Boolean = false
) {
    val isQuick: Boolean get() = slot == SaveStateRepository.QUICK_SLOT
}

internal interface SaveStateBackend {
    fun save(path: String, appVersion: String): SaveStateResult
    fun load(path: String, allowCrossSession: Boolean): SaveStateResult
    fun inspect(path: String): SaveStateResult
    fun delete(path: String): SaveStateResult
    fun captureThumbnail(path: String): Boolean
}

private object NativeSaveStateBackend : SaveStateBackend {
    override fun save(path: String, appVersion: String) = SaveStateBridge.save(path, appVersion)
    override fun load(path: String, allowCrossSession: Boolean) = SaveStateBridge.load(path, allowCrossSession)
    override fun inspect(path: String) = SaveStateBridge.inspect(path)
    override fun delete(path: String) = SaveStateBridge.delete(path)
    override fun captureThumbnail(path: String) = SaveStateBridge.captureThumbnail(path)
}

class SaveStateRepository internal constructor(
    private val context: Context,
    private val backend: SaveStateBackend = NativeSaveStateBackend
) {

    companion object {
        const val QUICK_SLOT = 0
        const val FIRST_SLOT = 1
        const val LAST_SLOT = 5
        val SLOT_ORDER = listOf(QUICK_SLOT, 1, 2, 3, 4, 5)

        private const val DIRECTORY = "savestates"
        private const val STATE_EXTENSION = ".ecvs"
        private const val THUMBNAIL_EXTENSION = ".jpg"
        private const val LOADING_MARKER = ".loading"
        private const val STAGING_DIRECTORY = "savestate-staging"
        private val operationLock = ReentrantLock()
    }

    fun slotsDirectory(titleId: String): File =
        File(EmulatorStorage.runtimeRoot(context), "$DIRECTORY/${sanitizeTitleId(titleId)}").apply { mkdirs() }

    fun gamesWithSlots(): List<String> = operationLock.withLock {
        val root = File(EmulatorStorage.runtimeRoot(context), DIRECTORY)
        if (!root.isDirectory) return@withLock emptyList()
        root.listFiles().orEmpty()
            .filter { it.isDirectory }
            .map { it.name }
            .sorted()
    }

    fun stateFile(titleId: String, slot: Int): File =
        File(slotsDirectory(titleId), baseName(slot) + STATE_EXTENSION)

    /** Automatic launches ignore absent or rejected files; explicit loads retain their normal errors. */
    fun validQuickStatePath(titleId: String): String? = operationLock.withLock {
        if (titleId.isBlank()) return@withLock null
        val file = stateFile(titleId, QUICK_SLOT)
        if (!file.isFile || file.length() == 0L) return@withLock null
        val inspection = backend.inspect(file.absolutePath)
        file.absolutePath.takeIf { inspection.isOk && inspection.titleId == titleId && inspection.engineVersion > 0 }
    }

    /**
     * True when [path] is a state of [titleId] that this build refuses only because another engine
     * version wrote it. Such a file is never loaded, converted or deleted here.
     */
    fun isStateFromOtherBuild(titleId: String, path: String): Boolean = operationLock.withLock {
        if (titleId.isBlank() || path.isBlank()) return@withLock false
        val file = File(path)
        if (!file.isFile || file.length() == 0L) return@withLock false
        val inspection = backend.inspect(file.absolutePath)
        inspection.isUnsupportedVersion && inspection.titleId == titleId
    }

    fun isQuickStateFromOtherBuild(titleId: String): Boolean =
        titleId.isNotBlank() && isStateFromOtherBuild(titleId, stateFile(titleId, QUICK_SLOT).absolutePath)

    fun thumbnailFile(titleId: String, slot: Int): File =
        File(slotsDirectory(titleId), baseName(slot) + THUMBNAIL_EXTENSION)

    /**
     * Validates an explicit resume request in the process that will load it: the file must be a
     * readable state of [titleId] that the engine can still interpret.
     */
    fun validStatePath(titleId: String, path: String): Boolean = operationLock.withLock {
        if (titleId.isBlank() || path.isBlank()) return@withLock false
        val file = File(path)
        if (!file.isFile || file.length() == 0L) return@withLock false
        val inspection = backend.inspect(file.absolutePath)
        inspection.isOk && inspection.titleId == titleId && inspection.engineVersion > 0
    }

    private fun loadingMarker(titleId: String): File = File(slotsDirectory(titleId), LOADING_MARKER)

    /** Written before a state is loaded at boot; a marker that is still there next launch means the load killed the process. */
    fun beginLoad(titleId: String, path: String) {
        if (titleId.isBlank()) return
        val _ = runCatching { loadingMarker(titleId).writeText(path) }
    }

    fun finishLoad(titleId: String) {
        if (titleId.isBlank()) return
        val _ = runCatching { loadingMarker(titleId).delete() }
    }

    /** The state path whose load never completed, or null. Does not clear the marker. */
    fun interruptedLoad(titleId: String): String? {
        if (titleId.isBlank()) return null
        val marker = loadingMarker(titleId)
        if (!marker.isFile) return null
        return runCatching { marker.readText() }.getOrDefault("")
    }

    /**
     * Removes leftovers of saves and loads the process never finished: archive temp files
     * (`<state>.xxxx-xxxx-xxxx.tmp`), staged previews (`.preview-*.jpg`) and the native
     * staging area. Only safe before this process starts any save or load.
     */
    fun sweepOrphans(): Int = operationLock.withLock {
        var removed = 0
        val root = File(EmulatorStorage.runtimeRoot(context), DIRECTORY)
        root.listFiles().orEmpty().filter { it.isDirectory }.forEach { directory ->
            directory.listFiles().orEmpty().filter { it.isFile && isOrphanName(it.name) }.forEach {
                if (runCatching { it.delete() }.getOrDefault(false)) removed++
            }
        }
        File(EmulatorStorage.cacheRoot(context), STAGING_DIRECTORY).listFiles().orEmpty().forEach {
            if (runCatching { it.deleteRecursively() }.getOrDefault(false)) removed++
        }
        removed
    }

    // Only these two shapes are orphans: "<slot>.ecvs.bak" (the state Writer::finalize replaced) is kept for manual recovery.
    private fun isOrphanName(name: String): Boolean =
        name.endsWith(".tmp") || (name.startsWith(".preview-") && name.endsWith(THUMBNAIL_EXTENSION))

    fun listSlots(titleId: String): List<SaveStateSlot> = operationLock.withLock {
        if (titleId.isBlank()) return@withLock emptyList()
        SLOT_ORDER.map { slot ->
            val state = stateFile(titleId, slot)
            val thumbnail = thumbnailFile(titleId, slot)
            val exists = state.isFile && state.length() > 0
            val inspection = if (exists) backend.inspect(state.absolutePath) else null
            SaveStateSlot(
                slot = slot,
                exists = exists,
                statePath = state.absolutePath.takeIf { exists },
                thumbnailPath = thumbnail.absolutePath.takeIf { thumbnail.isFile && thumbnail.length() > 0 },
                sizeBytes = if (exists) state.length() else 0L,
                timestamp = if (exists) state.lastModified() else 0L,
                sessionMatch = inspection?.sessionMatch ?: true,
                engineVersion = inspection?.engineVersion ?: 0,
                unsupported = inspection?.isUnsupportedVersion ?: false
            )
        }
    }

    fun slot(titleId: String, slot: Int): SaveStateSlot =
        listSlots(titleId).firstOrNull { it.slot == slot }
            ?: SaveStateSlot(slot, false, null, null, 0L, 0L, true, 0)

    fun latestSlot(titleId: String): Int? =
        listSlots(titleId)
            .filter { it.exists }
            .maxByOrNull { it.timestamp }
            ?.slot

    fun save(titleId: String, slot: Int, appVersion: String, captureThumbnail: Boolean = true): SaveStateResult =
        operationLock.withLock {
            var pendingThumbnail: File? = null
            try {
                if (titleId.isBlank()) {
                    return@withLock failed("missing title id")
                }
                val state = stateFile(titleId, slot)
                state.parentFile?.mkdirs()
                val thumbnail = thumbnailFile(titleId, slot)

                val stagedThumbnail = if (captureThumbnail) {
                    try {
                        File.createTempFile(".preview-", ".jpg", state.parentFile)
                    } catch (cancelled: CancellationException) {
                        throw cancelled
                    } catch (_: Exception) {
                        null
                    }
                } else null
                pendingThumbnail = stagedThumbnail
                val captured = stagedThumbnail != null && try {
                    backend.captureThumbnail(stagedThumbnail.absolutePath) && stagedThumbnail.length() > 0L
                } catch (cancelled: CancellationException) {
                    throw cancelled
                } catch (_: Exception) {
                    false
                }
                val result = backend.save(state.absolutePath, appVersion)
                if (result.isOk) {
                    // Publish the preview in the same repository critical section as the state.
                    val published = captured && try {
                        Files.move(stagedThumbnail.toPath(), thumbnail.toPath(),
                            StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING)
                        true
                    } catch (cancelled: CancellationException) {
                        throw cancelled
                    } catch (_: Exception) {
                        false
                    }
                    if (!published) {
                        thumbnail.delete()
                    }
                }
                result
            } catch (cancelled: CancellationException) {
                throw cancelled
            } catch (error: Exception) {
                ioError(titleId, error)
            } finally {
                try {
                    pendingThumbnail?.delete()
                } catch (_: Exception) {
                    // Temporary preview cleanup must not replace the save result.
                }
            }
        }.also {
            if (!it.isOk) Log.e("SaveStateRepository", "Save failed for $titleId slot $slot (${it.status}): ${it.error}")
        }

    fun load(titleId: String, slot: Int, allowCrossSession: Boolean = true): SaveStateResult =
        operationLock.withLock {
            try {
                val state = stateFile(titleId, slot)
                if (!state.isFile || state.length() == 0L) {
                    return@withLock failed("slot is empty")
                }
                backend.load(state.absolutePath, allowCrossSession)
            } catch (cancelled: CancellationException) {
                throw cancelled
            } catch (error: Exception) {
                ioError(titleId, error)
            }
        }.also {
            if (!it.isOk) Log.e("SaveStateRepository", "Load failed for $titleId slot $slot (${it.status}): ${it.error}")
        }

    fun delete(titleId: String, slot: Int): SaveStateResult = operationLock.withLock {
        // Traceability for vanished saves: who asked for the deletion. Native delete_state logs the file side.
        Log.w("SaveStateRepository", "delete title=$titleId slot=$slot caller=${callerFrames()}")
        try {
            val state = stateFile(titleId, slot)
            val result = if (state.isFile) backend.delete(state.absolutePath) else SaveStateResult(
                status = SaveStateResult.STATUS_OK,
                error = "",
                bytes = 0L,
                titleId = titleId,
                appVersion = "",
                engineVersion = 0,
                sessionMatch = true,
                timestamp = 0L
            )
            if (result.isOk) {
                thumbnailFile(titleId, slot).delete()
            }
            result
        } catch (cancelled: CancellationException) {
            throw cancelled
        } catch (error: Exception) {
            ioError(titleId, error)
        }
    }

    private fun callerFrames(): String = Throwable().stackTrace
        .filterNot { it.className.startsWith(SaveStateRepository::class.java.name) }
        .take(4).joinToString(" <- ") { "${it.className.substringAfterLast('.')}.${it.methodName}:${it.lineNumber}" }

    private fun baseName(slot: Int): String = if (slot == QUICK_SLOT) "quick" else "slot_$slot"

    private fun sanitizeTitleId(titleId: String): String =
        titleId.trim().uppercase(Locale.US).replace(Regex("[^A-Z0-9_-]"), "_").ifBlank { "UNKNOWN" }

    private fun failed(message: String): SaveStateResult = SaveStateResult(
        status = SaveStateResult.STATUS_INVALID_FILE,
        error = message,
        bytes = 0L,
        titleId = "",
        appVersion = "",
        engineVersion = 0,
        sessionMatch = true,
        timestamp = 0L
    )

    private fun ioError(titleId: String, error: Exception): SaveStateResult = SaveStateResult(
        status = SaveStateResult.STATUS_IO_ERROR,
        error = error.message ?: "save state operation failed",
        bytes = 0L,
        titleId = titleId,
        appVersion = "",
        engineVersion = 0,
        sessionMatch = true,
        timestamp = 0L
    )
}

fun formatSaveStateTimestamp(timestamp: Long): String {
    if (timestamp <= 0L) return ""
    return SimpleDateFormat("yyyy-MM-dd HH:mm", Locale.getDefault()).format(Date(timestamp))
}

fun formatSaveStateSize(bytes: Long): String {
    if (bytes <= 0L) return "0 B"
    val units = listOf("B", "KB", "MB", "GB")
    var value = bytes.toDouble()
    var index = 0
    while (value >= 1024.0 && index < units.lastIndex) {
        value /= 1024.0
        index++
    }
    return if (index == 0) {
        "${value.toLong()} ${units[index]}"
    } else {
        String.format(Locale.US, "%.1f %s", value, units[index])
    }
}
