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
)
