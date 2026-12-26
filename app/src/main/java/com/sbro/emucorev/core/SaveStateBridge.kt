// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import android.util.Log
import org.json.JSONObject

data class SaveStateResult(
    val status: String,
    val error: String,
    val bytes: Long,
    val titleId: String,
    val appVersion: String,
    val engineVersion: Int,
    val sessionMatch: Boolean,
    val timestamp: Long,
    val sessionUsable: Boolean = true
) {
    val isOk: Boolean get() = status == STATUS_OK
    val isSessionMismatch: Boolean get() = status == STATUS_SESSION_MISMATCH
    val isTitleMismatch: Boolean get() = status == STATUS_TITLE_MISMATCH
    /** Written by another engine version (saves are not converted between versions); the file is left in place. */
    val isUnsupportedVersion: Boolean get() = status == STATUS_UNSUPPORTED_VERSION
    val requiresRendererRestart: Boolean get() = status == STATUS_CONFIGURATION_MISMATCH && sessionUsable

    companion object {
        const val STATUS_OK = "ok"
        const val STATUS_NOT_RUNNING = "not-running"
        const val STATUS_INVALID_FILE = "invalid-file"
        const val STATUS_UNSUPPORTED_VERSION = "unsupported-version"
        const val STATUS_TITLE_MISMATCH = "title-mismatch"
        const val STATUS_CONFIGURATION_MISMATCH = "configuration-mismatch"
        const val STATUS_SESSION_MISMATCH = "session-mismatch"
        const val STATUS_NO_SPACE = "no-space"
        const val STATUS_IO_ERROR = "io-error"
        const val STATUS_INTERNAL_ERROR = "internal-error"
    }
}

object SaveStateBridge {
    external fun nativeSaveState(path: String, appVersion: String): String

    external fun nativeLoadState(path: String, allowCrossSession: Boolean): String

    external fun nativeInspectSaveState(path: String): String

    external fun nativeDeleteSaveState(path: String): String

    external fun nativeCaptureThumbnail(path: String, maxWidth: Int): Boolean

    external fun nativeGetRunningTitleId(): String

    fun runningTitleId(): String =
        runCatching { nativeGetRunningTitleId() }.getOrDefault("")

    fun save(path: String, appVersion: String): SaveStateResult =
        parse(runCatching { nativeSaveState(path, appVersion) }.getOrElse {
            Log.e("SaveStateBridge", "Native save failed", it)
            null
        }).also {
            if (!it.isOk) Log.e("SaveStateBridge", "Save failed (${it.status}): ${it.error}")
        }

    fun load(path: String, allowCrossSession: Boolean = false): SaveStateResult =
        parse(runCatching { nativeLoadState(path, allowCrossSession) }.getOrElse {
            Log.e("SaveStateBridge", "Native load failed", it)
            null
        }).also {
            if (!it.isOk) Log.e("SaveStateBridge", "Load failed (${it.status}): ${it.error}")
        }

    fun inspect(path: String): SaveStateResult =
        parse(runCatching { nativeInspectSaveState(path) }.getOrNull())

    fun delete(path: String): SaveStateResult =
        parse(runCatching { nativeDeleteSaveState(path) }.getOrNull())

    fun captureThumbnail(path: String, maxWidth: Int = 384): Boolean =
        runCatching { nativeCaptureThumbnail(path, maxWidth) }.getOrDefault(false)

    private fun parse(raw: String?): SaveStateResult {
        if (raw.isNullOrBlank()) {
            return SaveStateResult(
                status = SaveStateResult.STATUS_INTERNAL_ERROR,
                error = "empty native response",
                bytes = 0L,
                titleId = "",
                appVersion = "",
                engineVersion = 0,
                sessionMatch = true,
                timestamp = 0L
            )
        }
        return runCatching {
            val json = JSONObject(raw)
            SaveStateResult(
                status = json.optString("status", SaveStateResult.STATUS_INTERNAL_ERROR),
                error = json.optString("error", ""),
                bytes = json.optLong("bytes", 0L),
                titleId = json.optString("title", ""),
                appVersion = json.optString("appVersion", ""),
                engineVersion = json.optInt("engineVersion", 0),
                sessionMatch = json.optBoolean("sessionMatch", true),
                timestamp = json.optLong("timestamp", 0L),
                sessionUsable = json.optBoolean("sessionUsable", true)
            )
        }.getOrElse { error ->
            SaveStateResult(
                status = SaveStateResult.STATUS_INTERNAL_ERROR,
                error = error.message ?: "invalid native response",
                bytes = 0L,
                titleId = "",
                appVersion = "",
                engineVersion = 0,
                sessionMatch = true,
                timestamp = 0L
            )
        }
    }
}
