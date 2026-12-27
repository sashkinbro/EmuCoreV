// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.translations

import com.sbro.emucorev.core.AtomicTextFile
import kotlinx.serialization.Serializable
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.decodeFromJsonElement
import java.io.File
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URI
import java.net.URL
import java.util.Locale

/** A release of the game a translation was made for. An empty version: any. */
@Serializable
data class TranslationTitle(val id: String, val version: String = "")

/** A package that may be installed with one press: only what its authors agreed to have in the catalogue. */
@Serializable
data class TranslationPackage(val url: String, val size: Long = 0, val sha256: String)

@Serializable
data class CatalogTranslation(
    val id: String,
    val game: String,
    val language: String,
    val titles: List<TranslationTitle> = emptyList(),
    val version: String = "",
    val authors: String = "",
    /** The page of the authors: everything about the translation, and the files when there is no [file]. */
    val page: String = "",
    val source: String = "",
    /** What is translated: "text", "images", "voice"; "partial" when not all of it. */
    val content: List<String> = emptyList(),
    /** A hint for the player by language ("en", "uk"…): which language to choose in the game and the like. */
    val notes: Map<String, String> = emptyMap(),
    val file: TranslationPackage? = null
) {
    fun titleFor(titleId: String): TranslationTitle? = titles.firstOrNull { it.id.equals(titleId, ignoreCase = true) }

    fun note(locale: Locale): String = notes[locale.toLanguageTag()] ?: notes[locale.language] ?: notes["en"] ?: ""
}

internal object TranslationCatalog {
    const val FORMAT = 1
    private val json = Json { ignoreUnknownKeys = true }

    /** An entry this version of the app does not understand is left out; the others stay. */
    fun parse(text: String): List<CatalogTranslation> {
        val root = json.parseToJsonElement(text) as? JsonObject ?: throw IOException("Not a catalogue")
        val list = root["translations"] as? JsonArray ?: throw IOException("A catalogue without translations")
        return list.mapNotNull { element ->
            runCatching { json.decodeFromJsonElement<CatalogTranslation>(element) }.getOrNull()?.let(::checked)
        }.distinctBy { it.id }
    }

    private fun checked(entry: CatalogTranslation): CatalogTranslation? {
        if (!TranslationStore.isSafeId(entry.id) || entry.game.isBlank() || entry.language.isBlank()) return null
        val page = entry.page.takeIf(::isSecure).orEmpty()
        val file = entry.file?.takeIf { isSecure(it.url) && it.sha256.matches(Regex("[0-9a-fA-F]{64}")) }
        return if (page.isEmpty() && file == null) null else entry.copy(page = page, file = file)
    }

    fun isSecure(url: String): Boolean = runCatching { URI(url) }.getOrNull()
        ?.let { it.scheme.equals("https", ignoreCase = true) && !it.host.isNullOrBlank() && it.userInfo == null } == true

    /** "1.01", "01.01" and "1.01 " are one version. */
    fun sameVersion(one: String?, other: String?): Boolean = numbers(one) == numbers(other)

    private fun numbers(version: String?): List<Int> =
        version.orEmpty().trim().split('.', ',').map { it.toIntOrNull() ?: -1 }.dropLastWhile { it == 0 }
}

/** The list lives in its own repository and grows without a new version of the app. */
internal class TranslationCatalogRepository(private val cache: File, private val open: (String) -> HttpURLConnection = ::connect) {

    /** What was read the last time; empty when never. */
    fun cached(): List<CatalogTranslation> =
        if (!cache.isFile) emptyList() else runCatching { TranslationCatalog.parse(cache.readText()) }.getOrDefault(emptyList())

    fun load(): List<CatalogTranslation> {
        var failure: Throwable? = null
        for (url in URLS) {
            val result = runCatching {
                val text = read(url)
                TranslationCatalog.parse(text).also { AtomicTextFile.write(cache, text) }
            }
            result.onSuccess { return it }
            failure = result.exceptionOrNull()
        }
        throw TranslationException(TranslationFailure.NETWORK, "The catalogue of translations is not available", failure)
    }

    private fun read(url: String): String {
        val connection = open(url)
        try {
            if (connection.responseCode !in 200..299) throw IOException("HTTP ${connection.responseCode}")
            return connection.inputStream.use { input ->
                val bytes = input.readNBytesCompat(MAX_BYTES + 1)
                if (bytes.size > MAX_BYTES) throw IOException("The catalogue is too large")
                bytes.toString(Charsets.UTF_8)
            }
        } finally {
            connection.disconnect()
        }
    }

    companion object {
        private const val MAX_BYTES = 8 * 1024 * 1024
        private const val REPOSITORY = "sashkinbro/EmuCoreV-Translations"
        val URLS = listOf(
            "https://raw.githubusercontent.com/$REPOSITORY/main/catalog.json",
            "https://cdn.jsdelivr.net/gh/$REPOSITORY@main/catalog.json"
        )

        fun connect(url: String): HttpURLConnection = (URL(url).openConnection() as HttpURLConnection).apply {
            connectTimeout = 12_000
            readTimeout = 30_000
            instanceFollowRedirects = true
            setRequestProperty("User-Agent", "EmuCoreV")
        }
    }
}

/** InputStream.readNBytes is there only from Android 13. */
private fun java.io.InputStream.readNBytesCompat(limit: Int): ByteArray {
    val output = java.io.ByteArrayOutputStream()
    val buffer = ByteArray(DEFAULT_BUFFER_SIZE)
    while (output.size() < limit) {
        val read = read(buffer, 0, minOf(buffer.size, limit - output.size()))
        if (read < 0) break
        output.write(buffer, 0, read)
    }
    return output.toByteArray()
}
