// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import android.content.Context
import org.json.JSONArray
import java.io.File
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL

data class RemoteGpuDriver(
    val id: String,
    val name: String,
    val variant: String,
    val gpu: String,
    val description: String,
    val recommended: Boolean,
    val downloadUrl: String,
    val sourceUrl: String,
    val credits: String,
    val sizeBytes: Long?,
    val supportedGpuModels: List<String> = emptyList(),
    val family: GpuDriverFamily = GpuDriverFamily.OTHER,
    val version: String = "",
    val tag: String = "",
    val archiveSha256: String? = null
)

class GpuDriverCatalogRepository(private val context: Context) {

    fun loadCatalog(): List<RemoteGpuDriver> {
        var lastFailure: Throwable? = null
        for (catalogUrl in CATALOG_URLS) {
            val result = runCatching {
                val connection = openConnection(catalogUrl, "application/json,text/plain,*/*")
                try {
                    ensureSuccess(connection, "driver catalog")
                    connection.inputStream.bufferedReader().use { reader ->
                        parseCatalog(reader.readText())
                    }
                } finally {
                    connection.disconnect()
                }
            }
            result.onSuccess { return it }
            lastFailure = result.exceptionOrNull()
        }
        throw IOException("Driver catalog unavailable", lastFailure)
    }

    fun downloadDriver(driver: RemoteGpuDriver, onProgress: (Float) -> Unit): File {
        val target = File(context.cacheDir, "gpu-drivers/${driver.safeArchiveName()}")
        target.parentFile?.mkdirs()
        if (target.exists()) {
            target.delete()
        }

        val connection = openConnection(driver.downloadUrl, "application/zip,application/octet-stream,*/*").apply {
            readTimeout = 60_000
        }
        try {
            ensureSuccess(connection, "driver archive")
            val total = connection.contentLengthLong.takeIf { it > 0L } ?: driver.sizeBytes ?: -1L
            var copied = 0L
            connection.inputStream.use { input ->
                target.outputStream().use { output ->
                    val buffer = ByteArray(DEFAULT_BUFFER_SIZE)
                    while (true) {
                        val read = input.read(buffer)
                        if (read <= 0) break
                        output.write(buffer, 0, read)
                        copied += read
                        if (total > 0L) {
                            onProgress((copied.toFloat() / total.toFloat()).coerceIn(0f, 1f))
                        }
                    }
                }
            }
        } finally {
            connection.disconnect()
        }
        if (driver.archiveSha256 != null && gpuDriverSha256(target) != driver.archiveSha256.lowercase()) {
            target.delete()
            throw IOException("Driver archive checksum does not match the catalog package")
        }
        onProgress(1f)
        return target
    }

    private fun parseCatalog(json: String): List<RemoteGpuDriver> = parseGpuDriverCatalog(json)

    private fun RemoteGpuDriver.safeArchiveName(): String {
        val rawName = downloadUrl.substringBefore('?').substringAfterLast('/').ifBlank { "$id.zip" }
        val safeName = rawName.replace(Regex("[^A-Za-z0-9._-]"), "_")
        return if (safeName.endsWith(".zip", ignoreCase = true)) safeName else "$safeName.zip"
    }

    private fun openConnection(url: String, accept: String): HttpURLConnection {
        return (URL(url).openConnection() as HttpURLConnection).apply {
            connectTimeout = 12_000
            readTimeout = 20_000
            instanceFollowRedirects = true
            setRequestProperty("Accept", accept)
            setRequestProperty("User-Agent", "EmuCoreV/${context.packageName}")
        }
    }

    private fun ensureSuccess(connection: HttpURLConnection, label: String) {
        val responseCode = connection.responseCode
        if (responseCode !in 200..299) {
            val responseMessage = connection.responseMessage.orEmpty().ifBlank { "HTTP $responseCode" }
            throw IOException("Could not load $label: $responseMessage")
        }
    }

    companion object {
        val CATALOG_URLS = listOf(
            "https://raw.githubusercontent.com/sashkinbro/EmuCoreV-Drivers/main/drivers.json",
            "https://github.com/sashkinbro/EmuCoreV-Drivers/raw/main/drivers.json",
            "https://cdn.jsdelivr.net/gh/sashkinbro/EmuCoreV-Drivers@main/drivers.json"
        )
    }
}

/** Package declarations belong to their exact row/version, never a newest-family lookup. */
internal fun parseGpuDriverCatalog(json: String): List<RemoteGpuDriver> {
        val array = JSONArray(json)
        return buildList {
            for (index in 0 until array.length()) {
                val item = array.getJSONObject(index)
                val downloadUrl = item.optString("downloadUrl")
                val id = item.optString("id")
                if (id.isBlank() || downloadUrl.isBlank()) continue
                add(
                    RemoteGpuDriver(
                        id = id,
                        name = item.optString("name", id),
                        variant = item.optString("variant"),
                        gpu = item.optString("gpu"),
                        description = item.optString("description"),
                        recommended = item.optBoolean("recommended", false),
                        downloadUrl = downloadUrl,
                        sourceUrl = item.optString("sourceUrl"),
                        credits = item.optString("credits"),
                        sizeBytes = item.optLong("sizeBytes").takeIf { it > 0L },
                        supportedGpuModels = item.optJSONArray("supportedGpuModels")?.let { models ->
                            (0 until models.length()).mapNotNull { i ->
                                (models.opt(i) as? String)?.trim()?.takeIf(String::isNotEmpty)
                            }.distinct()
                        }.orEmpty(),
                        family = GpuDriverCompatibility.catalogFamily(
                            item.optString("family"), id, item.optString("name"), item.optString("gpu")
                        ),
                        version = item.optString("version"),
                        tag = item.optString("tag"),
                        archiveSha256 = item.optString("sha256").lowercase()
                            .takeIf { it.matches(Regex("[a-f0-9]{64}")) }
                    )
                )
            }
        }
    }
