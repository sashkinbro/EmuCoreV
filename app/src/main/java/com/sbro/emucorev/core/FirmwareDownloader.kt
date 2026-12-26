// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.io.InputStream
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest

/** Why a firmware download was rejected. */
class FirmwareDownloadException(
    val reason: Reason,
    message: String,
    cause: Throwable? = null,
    /** The failure came from the connection (retry on the next URL is sensible), not from the content. */
    val transport: Boolean = false,
    /** The address was already delivering the file when it failed. */
    val midway: Boolean = false
) : IOException(message, cause) {
    enum class Reason {
        /** Could not connect / the server answered with an error / the connection broke. */
        NETWORK,

        /** The stream ended before the announced (or pinned) length. */
        TRUNCATED,

        /** The data does not start with the SCEUF PUP magic. */
        NOT_PUP,

        /** Complete and a PUP, but not the pinned file. */
        HASH_MISMATCH,

        /** The finished file could not be moved into place. */
        FINALIZE,

        /** The received data could not be written: most likely the storage is full. */
        STORAGE,

        /** The caller cancelled. */
        CANCELLED
    }

    /** The file arrived but is not what was asked for (as opposed to a connectivity problem). */
    val isCorruptDownload: Boolean
        get() = reason == Reason.TRUNCATED || reason == Reason.NOT_PUP || reason == Reason.HASH_MISMATCH

    /** Another address could still deliver the file. */
    internal val isTransport: Boolean get() = transport || reason == Reason.NETWORK

    /** No other address can help. */
    internal val isFinal: Boolean
        get() = reason == Reason.CANCELLED || reason == Reason.FINALIZE || reason == Reason.STORAGE
}

/**
 * Downloads a [FirmwareSource] and refuses to hand out anything that is not exactly the pinned file.
 *
 * Streams to `<name>.part` while hashing, then checks: bytes received == announced length (if any) == pinned size,
 * SCEUF magic, SHA-256. Only a file that passes is renamed to its final name; `.part` is deleted on every other path.
 * https is tried first; plain http is used only when the https connection itself fails (connect, TLS, HTTP error,
 * broken stream), never after a validation failure.
 *
 * A connection that breaks on the way is not the end of the download: it goes on from the byte it stopped at, first on
 * the same address, then on the next one (every address serves the same pinned file), and the whole list is tried again
 * after a short pause. A finished file from an earlier attempt is used as it is.
 *
 * One instance serves one download.
 */
class FirmwareDownloader(
    private val openConnection: (String) -> HttpURLConnection = { URL(it).openConnection() as HttpURLConnection },
    private val connectTimeoutMs: Int = 10_000,
    private val readTimeoutMs: Int = 20_000,
    private val sleep: (Long) -> Unit = Thread::sleep
) {
    @Volatile private var aborted = false
    @Volatile private var active: HttpURLConnection? = null

    /** Ends the download at once, a read that waits for the network included. Closes a socket: not for the main thread. */
    fun abort() {
        aborted = true
        val _ = runCatching { active?.disconnect() }
    }

    /**
     * Try the official Sony URLs first, then use a separately configured relay only if that path fails.
     * Both paths go through the same size, PUP magic and SHA-256 validation before a file is returned.
     */
    fun downloadWithFallback(
        source: FirmwareSource,
        directory: File,
        fallbackUrls: List<String>,
        urls: List<String> = source.candidateUrls,
        isCancelled: () -> Boolean = { false },
        onProgress: (downloaded: Long, total: Long) -> Unit = { _, _ -> }
    ): File = downloadWithFallbacks(
        source = source,
        directory = directory,
        fallbackBranches = listOf(fallbackUrls),
        urls = urls,
        isCancelled = isCancelled,
        onProgress = onProgress
    )

    /** Try fallback providers in order; a failed provider never weakens the pinned-file checks. */
    fun downloadWithFallbacks(
        source: FirmwareSource,
        directory: File,
        fallbackBranches: List<List<String>>,
        urls: List<String> = source.candidateUrls,
        isCancelled: () -> Boolean = { false },
        onProgress: (downloaded: Long, total: Long) -> Unit = { _, _ -> }
    ): File = transfer(source, directory, isCancelled) { partial, stopped ->
        // A provider that answered with other content will answer with it again: it is left out of the next rounds.
        val branches = (listOf(urls) + fallbackBranches).filterTo(mutableListOf()) { it.isNotEmpty() }
        var lastError: FirmwareDownloadException? = null
        for (round in 0..ROUND_PAUSES_MS.size) {
            if (round > 0) {
                // What has arrived is worth a longer wait than an error that shows from the start.
                if (branches.isEmpty() || round > ROUNDS_WITHOUT_DATA && partial.size == 0L) break
                pause(ROUND_PAUSES_MS[round - 1], stopped)
            }
            for (branch in branches.toList()) {
                try {
                    fetchFirst(branch, source, partial, stopped, onProgress)
                    return@transfer
                } catch (error: FirmwareDownloadException) {
                    lastError?.let(error::addSuppressed)
                    if (error.isFinal) throw error
                    if (!error.isTransport) branches -= branch
                    lastError = error
                }
            }
        }
        throw lastError ?: noUrl()
    }

    fun download(
        source: FirmwareSource,
        directory: File,
        urls: List<String> = source.candidateUrls,
        isCancelled: () -> Boolean = { false },
        onProgress: (downloaded: Long, total: Long) -> Unit = { _, _ -> }
    ): File = transfer(source, directory, isCancelled) { partial, stopped ->
        fetchFirst(urls, source, partial, stopped, onProgress)
    }

    private fun transfer(
        source: FirmwareSource,
        directory: File,
        isCancelled: () -> Boolean,
        fetchAll: (Partial, () -> Boolean) -> Unit
    ): File {
        directory.mkdirs()
        val target = File(directory, source.fileName)
        if (isPinnedFile(target, source)) return target
        target.delete()
        val partial = Partial(File(directory, source.fileName + ".part"))
        partial.reset()
        try {
            fetchAll(partial) { aborted || isCancelled() }
            if (!partial.file.renameTo(target)) {
                throw FirmwareDownloadException(FirmwareDownloadException.Reason.FINALIZE, "Could not finalize firmware download")
            }
            return target
        } finally {
            partial.file.delete()
        }
    }

    /** Fills [partial] from the first address that delivers; the next one is for connection failures only. */
    private fun fetchFirst(
        urls: List<String>,
        source: FirmwareSource,
        partial: Partial,
        isCancelled: () -> Boolean,
        onProgress: (Long, Long) -> Unit
    ) {
        var lastError: FirmwareDownloadException? = null
        for (url in urls) {
            var wasted = 0
            while (true) {
                val before = partial.size
                try {
                    fetch(url, source, partial, isCancelled, onProgress)
                    return
                } catch (error: FirmwareDownloadException) {
                    if (error.isFinal) throw error
                    if (!error.isTransport) {
                        partial.reset()
                        throw error
                    }
                    lastError = error
                    // Only an address that was delivering is worth asking again, and only while that gets further.
                    if (!error.midway) break
                    if (partial.size <= before && ++wasted >= MAX_WASTED_ATTEMPTS) break
                    pause(RECONNECT_PAUSE_MS, isCancelled)
                }
            }
        }
        throw lastError ?: noUrl()
    }

    private fun fetch(
        url: String,
        source: FirmwareSource,
        partial: Partial,
        isCancelled: () -> Boolean,
        onProgress: (Long, Long) -> Unit
    ) {
        if (isCancelled()) throw cancelled()
        val connection = try {
            openConnection(url)
        } catch (error: IOException) {
            throw FirmwareDownloadException(FirmwareDownloadException.Reason.NETWORK, "Cannot open $url", error)
        }
        active = connection
        var delivering = false
        try {
            connection.connectTimeout = connectTimeoutMs
            connection.readTimeout = readTimeoutMs
            connection.requestMethod = "GET"
            connection.instanceFollowRedirects = true
            connection.setRequestProperty("User-Agent", "EmuCoreV Android")
            // A transparently compressed body has no usable Content-Length and cannot be pinned to a size.
            connection.setRequestProperty("Accept-Encoding", "identity")
            if (partial.size > 0) connection.setRequestProperty("Range", "bytes=${partial.size}-")

            connection.connect()
            val code = connection.responseCode
            if (code !in 200..299) {
                if (code == HTTP_RANGE_NOT_SATISFIABLE) partial.reset()
                throw FirmwareDownloadException(FirmwareDownloadException.Reason.NETWORK, "HTTP $code")
            }
            val continues = code == HttpURLConnection.HTTP_PARTIAL &&
                connection.getHeaderField("Content-Range").orEmpty().startsWith("bytes ${partial.size}-")
            // The whole file comes again from an address that cannot continue.
            if (!continues) partial.reset()
            val length = connection.contentLengthLong
            val announced = if (length > 0) partial.size + length else -1L
            delivering = true
            partial.pieces++
            onProgress(partial.size, source.sizeBytes)
            connection.inputStream.use { input -> receive(input, source, partial, isCancelled, onProgress) }
            validate(source, announced, partial)
            onProgress(partial.size, partial.size)
        } catch (error: FirmwareDownloadException) {
            throw error
        } catch (error: IOException) {
            if (isCancelled()) throw cancelled(error)
            throw FirmwareDownloadException(
                FirmwareDownloadException.Reason.NETWORK, "Download interrupted: ${error.message}", error, midway = delivering
            )
        } finally {
            active = null
            connection.disconnect()
        }
    }

    private fun receive(
        input: InputStream,
        source: FirmwareSource,
        partial: Partial,
        isCancelled: () -> Boolean,
        onProgress: (Long, Long) -> Unit
    ) {
        partial.appending { write ->
            val buffer = ByteArray(64 * 1024)
            var lastEmitted = partial.size
            while (true) {
                if (isCancelled()) throw cancelled()
                val read = input.read(buffer)
                if (read < 0) break
                if (read == 0) continue
                write(buffer, read)
                // Someone else's page (a sign-in page of the network, a block page) shows at once.
                if (!partial.startsLike(MAGIC)) throw notPup()
                if (partial.size > source.sizeBytes) {
                    throw FirmwareDownloadException(
                        FirmwareDownloadException.Reason.TRUNCATED, "Received more than ${source.sizeBytes} bytes"
                    )
                }
                if (partial.size - lastEmitted > PROGRESS_STEP) {
                    lastEmitted = partial.size
                    onProgress(partial.size, source.sizeBytes)
                }
            }
        }
    }

    private fun validate(source: FirmwareSource, announced: Long, partial: Partial) {
        if (partial.size != source.sizeBytes) {
            throw FirmwareDownloadException(
                FirmwareDownloadException.Reason.TRUNCATED,
                "Received ${partial.size} bytes, expected ${source.sizeBytes}",
                // It ended before its own announced end, or never told the length: the connection broke.
                transport = announced <= 0 || partial.size < announced,
                midway = true
            )
        }
        if (!partial.isLike(MAGIC)) throw notPup()
        val hex = partial.sha256()
        if (!hex.equals(source.sha256, ignoreCase = true)) {
            val stitched = partial.pieces > 1
            partial.reset()
            throw FirmwareDownloadException(
                FirmwareDownloadException.Reason.HASH_MISMATCH,
                "SHA-256 mismatch: $hex",
                // Pieces that do not fit together say nothing about the file: it deserves one straight attempt.
                transport = stitched,
                midway = stitched
            )
        }
    }

    private fun isPinnedFile(file: File, source: FirmwareSource): Boolean {
        if (!file.isFile || file.length() != source.sizeBytes) return false
        val digest = MessageDigest.getInstance("SHA-256")
        return try {
            file.inputStream().use { input ->
                val buffer = ByteArray(256 * 1024)
                while (true) {
                    val read = input.read(buffer)
                    if (read < 0) break
                    digest.update(buffer, 0, read)
                }
            }
            digest.digest().toHex().equals(source.sha256, ignoreCase = true)
        } catch (_: IOException) {
            false
        }
    }

    private fun pause(millis: Long, isCancelled: () -> Boolean) {
        var left = millis
        while (left > 0) {
            if (isCancelled()) throw cancelled()
            val step = minOf(left, PAUSE_STEP_MS)
            sleep(step)
            left -= step
        }
    }

    /** What has arrived so far, whichever connections it came over. */
    private class Partial(val file: File) {
        private var digest = MessageDigest.getInstance("SHA-256")
        private val start = ByteArray(MAGIC.size)
        var size = 0L
            private set
        var pieces = 0

        fun reset() {
            file.delete()
            digest = MessageDigest.getInstance("SHA-256")
            size = 0L
            pieces = 0
        }

        fun appending(block: (write: (ByteArray, Int) -> Unit) -> Unit) {
            val output = storage { FileOutputStream(file, true) }
            output.use {
                block { bytes, count ->
                    storage { output.write(bytes, 0, count) }
                    digest.update(bytes, 0, count)
                    for (i in 0 until count) {
                        val at = size + i
                        if (at >= start.size) break
                        start[at.toInt()] = bytes[i]
                    }
                    size += count
                }
                storage { output.fd.sync() }
            }
        }

        fun startsLike(magic: ByteArray): Boolean {
            val known = minOf(size, magic.size.toLong()).toInt()
            return (0 until known).all { start[it] == magic[it] }
        }

        fun isLike(magic: ByteArray): Boolean = size >= magic.size && startsLike(magic)

        fun sha256(): String = (digest.clone() as MessageDigest).digest().toHex()

        private inline fun <T> storage(action: () -> T): T = try {
            action()
        } catch (error: IOException) {
            throw FirmwareDownloadException(
                FirmwareDownloadException.Reason.STORAGE, "Cannot write the download: ${error.message}", error
            )
        }
    }

    private companion object {
        val MAGIC = "SCEUF".toByteArray(Charsets.US_ASCII)
        const val PROGRESS_STEP = 512L * 1024
        const val HTTP_RANGE_NOT_SATISFIABLE = 416

        /** Connections to one address in a row that may end without getting further. */
        const val MAX_WASTED_ATTEMPTS = 3
        const val RECONNECT_PAUSE_MS = 1_000L
        const val PAUSE_STEP_MS = 100L

        /** The whole list is gone through once more after each of these pauses; the later ones only save what has arrived. */
        val ROUND_PAUSES_MS = longArrayOf(2_000L, 5_000L, 10_000L, 20_000L)
        const val ROUNDS_WITHOUT_DATA = 2

        fun ByteArray.toHex(): String = joinToString("") { "%02x".format(it) }
        fun cancelled(cause: Throwable? = null) =
            FirmwareDownloadException(FirmwareDownloadException.Reason.CANCELLED, "Cancelled", cause)
        fun notPup() = FirmwareDownloadException(FirmwareDownloadException.Reason.NOT_PUP, "Not a PUP (missing SCEUF magic)")
        fun noUrl() = FirmwareDownloadException(FirmwareDownloadException.Reason.NETWORK, "No download URL")
    }
}
