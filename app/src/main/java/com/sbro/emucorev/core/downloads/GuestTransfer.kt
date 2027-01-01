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

/** Life cycle of one guest (PS Vita app) transfer: a sceHttp body download and/or a promoter install. */
enum class GuestTransferPhase { QUEUED, DOWNLOADING, PAUSED, DOWNLOAD_FAILED, DOWNLOADED, INSTALLING, INSTALLED, INSTALL_FAILED }

/** What every UI (Compose library, native shell) shows for one transfer; see [GuestDownloads.snapshot]. */
data class GuestTransfer(
    /** DownloadManager id as a decimal string, or "install:<contentId or titleId>" for an install without a download. */
    val key: String,
    /** "" until known. */
    val titleId: String,
    /** "" until known. */
    val contentId: String,
    /** Display name, "" until known. */
    val title: String,
    val phase: GuestTransferPhase,
    val bytesDone: Long,
    /** -1 when unknown. */
    val bytesTotal: Long,
    /** 0..100, meaningful while [GuestTransferPhase.INSTALLING]. */
    val installPercent: Int,
    val updatedAtMs: Long,
    /** A failed install whose package is still kept: [GuestDownloads.retryInstall] tries again. */
    val retryable: Boolean = false,
    /** Absolute path of the title's icon (PNG; sce_sys/icon0.png of the package, then of the installed title), "" until known. */
    val iconPath: String = "",
    /** Smoothed download speed while downloading, -1 when unknown. */
    val bytesPerSecond: Long = -1L,
    /** Estimated seconds until the download completes, -1 when unknown. */
    val etaSeconds: Long = -1L,
    /** Refused before downloading: not PS Vita content (PSP/PSX/PSM), phase DOWNLOAD_FAILED. */
    val unsupported: Boolean = false,
    /** What the install needs and the storage does not have: free bytes needed in all, 0 when there is room (or nothing to install). */
    val storageNeeded: Long = 0L,
)
