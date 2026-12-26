// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import android.content.Context
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL

/** The frame rate a game runs at, chosen per game. [fileValue] is what the native core reads at boot. */
enum class GameFrameRateMode(val fileValue: String?) {
    DEFAULT(null),
    FPS_30("30"),
    FPS_60("60");

    companion object {
        fun fromFileValue(value: String?): GameFrameRateMode = entries.firstOrNull { it.fileValue == value?.trim() } ?: DEFAULT
    }
}

/** What the core did with the mode at the last boot of the game (written by interface.cpp). */
enum class GameFrameRateOutcome(val fileValue: String) {
    /** A VitaGrafix frame-rate patch for this exact game version was applied. */
    PATCH("patch"),

    /** No patch: 60 FPS came from shortening the game's vblank waits (some games then run too fast). */
    HACK("hack"),

    /** No patch: 30 FPS is only a cap on the frames shown; the game itself keeps its pace. */
    LIMIT("limit");

    companion object {
        fun fromFileValue(value: String?): GameFrameRateOutcome? = entries.firstOrNull { it.fileValue == value?.trim() }
    }
}

/**
 * Per-game frame-rate modes and the VitaGrafix patch list they use.
 *
 * Files live in `<storage>/patch/fps/` (the core's patch path): `<TITLEID>.txt` holds the mode, `<TITLEID>.status`
 * the outcome of the last boot, and `patchlist.txt` the list downloaded from the patch authors' own repository
 * (never mirrored by us: jsDelivr only serves that same GitHub repository).
 */
object GameFrameRate {
    private const val OWNER_REPO_PATH = "Electry/VitaGrafixPatchlist/master/patchlist.txt"
    const val PATCHLIST_SOURCE = "https://github.com/Electry/VitaGrafixPatchlist"
    internal val PATCHLIST_URLS = listOf(
        "https://raw.githubusercontent.com/$OWNER_REPO_PATH",
        "https://github.com/Electry/VitaGrafixPatchlist/raw/master/patchlist.txt",
        "https://cdn.jsdelivr.net/gh/Electry/VitaGrafixPatchlist@master/patchlist.txt"
    )
    private const val MAX_PATCHLIST_BYTES = 2 * 1024 * 1024
    private val TITLE_ID = Regex("^[A-Z]{4}[0-9]{5}$")
    private val HEADER = Regex("""^\[\s*([A-Za-z]{4}[0-9]{5})\s*(?:,[^\]]*)?]""")

    fun directory(context: Context): File = File(EmulatorStorage.storageRoot(context), "patch/fps")

    private fun patchlistFile(context: Context) = File(directory(context), "patchlist.txt")

    internal fun isValidTitleId(titleId: String): Boolean = TITLE_ID.matches(titleId)

    fun mode(context: Context, titleId: String): GameFrameRateMode {
        if (!isValidTitleId(titleId)) return GameFrameRateMode.DEFAULT
        val file = File(directory(context), "$titleId.txt")
        return if (file.isFile) GameFrameRateMode.fromFileValue(runCatching { file.readText() }.getOrNull()) else GameFrameRateMode.DEFAULT
    }

    fun setMode(context: Context, titleId: String, mode: GameFrameRateMode) {
        if (!isValidTitleId(titleId)) return
        val file = File(directory(context), "$titleId.txt")
        val value = mode.fileValue
        if (value == null) {
            file.delete()
        } else {
            file.parentFile?.mkdirs()
            file.writeText(value)
        }
        // The outcome belongs to the previous mode; the next boot writes a new one.
        File(directory(context), "$titleId.status").delete()
    }

    fun lastOutcome(context: Context, titleId: String): GameFrameRateOutcome? {
        if (!isValidTitleId(titleId)) return null
        val file = File(directory(context), "$titleId.status")
        return if (file.isFile) GameFrameRateOutcome.fromFileValue(runCatching { file.readText().lineSequence().firstOrNull() }.getOrNull()) else null
    }

    fun hasPatchlist(context: Context): Boolean = patchlistFile(context).isFile

    /** Title IDs that have a frame-rate (@FPS) patch in the downloaded list; empty before the first download. */
    fun patchedTitles(context: Context): Set<String> {
        val file = patchlistFile(context)
        if (!file.isFile) return emptySet()
        return runCatching { parseFpsTitles(file.readText()) }.getOrDefault(emptySet())
    }

    /** Mirrors the core's grouping: headers that follow each other share the lines below them. */
    internal fun parseFpsTitles(text: String): Set<String> {
        val titles = linkedSetOf<String>()
        val group = mutableListOf<String>()
        var groupHasContent = false
        var feature = ""
        text.lineSequence().forEach { raw ->
            val line = raw.substringBefore('#').trim()
            if (line.isEmpty()) return@forEach
            if (line.startsWith("[")) {
                if (groupHasContent) {
                    group.clear()
                    groupHasContent = false
                }
                feature = ""
                HEADER.find(line)?.groupValues?.get(1)?.uppercase()?.let(group::add)
                return@forEach
            }
            groupHasContent = true
            if (line.startsWith("@")) {
                feature = line.lowercase()
                return@forEach
            }
            if (feature == "@fps") titles += group
        }
        return titles
    }

    /** A real patch list: has game headers and @FPS sections, and nothing that looks like an HTML error page. */
    internal fun looksLikePatchlist(text: String): Boolean =
        text.length in 1..MAX_PATCHLIST_BYTES &&
            !text.trimStart().startsWith("<") &&
            parseFpsTitles(text).isNotEmpty()

    /** Downloads the list from its source repository, trying each host in turn. */
    suspend fun downloadPatchlist(context: Context): Result<Int> = withContext(Dispatchers.IO) {
        var lastError: Throwable = IOException("No source")
        for (url in PATCHLIST_URLS) {
            val text = runCatching { fetch(url) }.getOrElse {
                lastError = it
                null
            } ?: continue
            if (!looksLikePatchlist(text)) {
                lastError = IOException("Unexpected content from $url")
                continue
            }
            val target = patchlistFile(context)
            target.parentFile?.mkdirs()
            val temp = File(target.parentFile, "patchlist.txt.part")
            temp.writeText(text)
            if (!temp.renameTo(target)) {
                target.delete()
                if (!temp.renameTo(target)) {
                    temp.delete()
                    return@withContext Result.failure(IOException("Cannot write ${target.path}"))
                }
            }
            return@withContext Result.success(parseFpsTitles(text).size)
        }
        Result.failure(lastError)
    }

    private fun fetch(url: String): String {
        val connection = URL(url).openConnection() as HttpURLConnection
        try {
            connection.connectTimeout = 15_000
            connection.readTimeout = 20_000
            connection.instanceFollowRedirects = true
            connection.setRequestProperty("User-Agent", "EmuCoreV")
            if (connection.responseCode !in 200..299) throw IOException("HTTP ${connection.responseCode} from $url")
            val bytes = connection.inputStream.use { input ->
                val buffer = java.io.ByteArrayOutputStream()
                val chunk = ByteArray(16 * 1024)
                while (true) {
                    val read = input.read(chunk)
                    if (read < 0) break
                    buffer.write(chunk, 0, read)
                    if (buffer.size() > MAX_PATCHLIST_BYTES) throw IOException("Patch list too large")
                }
                buffer.toByteArray()
            }
            return bytes.toString(Charsets.UTF_8)
        } finally {
            connection.disconnect()
        }
    }
}
