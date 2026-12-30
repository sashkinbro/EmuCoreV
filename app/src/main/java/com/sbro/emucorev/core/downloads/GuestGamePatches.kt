// SPDX-FileCopyrightText: 2026 EmuCoreV team
// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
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

import android.content.Context
import android.util.Log
import com.sbro.emucorev.core.EmulatorStorage
import com.sbro.emucorev.core.VitaSfoParser
import org.w3c.dom.Element
import java.io.ByteArrayInputStream
import java.io.File
import java.net.HttpURLConnection
import java.net.URL
import javax.crypto.Mac
import javax.crypto.spec.SecretKeySpec
import javax.xml.parsers.DocumentBuilderFactory

/** The newest update of a title: one package that holds every file the update changes. */
internal data class GamePatch(val version: String, val url: String, val size: Long, val title: String)

/**
 * The console's list of a title's updates (<title id>-ver.xml on the content servers).
 *
 * Every <package> is one update, oldest first. "cumulative" ones (or without a type) are whole. An
 * "incremental" one is only a step from the update before it: its unchanged files are left out (listed, but
 * empty), so it cannot be put on the game alone. The last incremental one carries a <hybrid_package>, the
 * whole update in one package, and that is the one to take.
 */
internal object GamePatchIndex {
    private const val HOST = "gs-sec.ww.np.dl.playstation.net"
    private const val CONTENT_DOMAIN = ".playstation.net"

    // the system's key of the update addresses (public: every console has the same one)
    private const val KEY = "e5e278aa1ee34082a088279c83f9bbc806821c52f2ab5d2b4abd995450355114"

    private val TITLE_ID = Regex("[A-Z]{4}[0-9]{5}")
    private val VERSION = Regex("[0-9]{1,3}\\.[0-9]{1,3}")

    fun url(titleId: String): String? {
        if (!TITLE_ID.matches(titleId)) return null
        val key = KEY.chunked(2).map { it.toInt(16).toByte() }.toByteArray()
        val hash = Mac.getInstance("HmacSHA256").apply { init(SecretKeySpec(key, "HmacSHA256")) }
            .doFinal("np_$titleId".toByteArray(Charsets.US_ASCII)).joinToString("") { "%02x".format(it.toInt() and 0xFF) }
        return "http://$HOST/pl/np/$titleId/$hash/$titleId-ver.xml"
    }

    /** The newest update of [titleId] as one whole package; null when there is none that can be taken. */
    fun newest(xml: String, titleId: String): GamePatch? {
        if (xml.isBlank() || xml.contains("<!DOCTYPE", ignoreCase = true)) return null
        val root = runCatching {
            DocumentBuilderFactory.newInstance().newDocumentBuilder().parse(ByteArrayInputStream(xml.trim().toByteArray(Charsets.UTF_8))).documentElement
        }.getOrNull() ?: return null
        if (root.tagName != "titlepatch" || root.getAttribute("titleid") != titleId) return null
        val nodes = root.getElementsByTagName("package")
        val last = (0 until nodes.length).map { nodes.item(it) as Element }
            .filter { VERSION.matches(it.getAttribute("version")) }
            .maxWithOrNull { a, b -> compareVersions(a.getAttribute("version"), b.getAttribute("version")) } ?: return null
        val whole = last.getElementsByTagName("hybrid_package").item(0) as Element?
            ?: last.takeIf { it.getAttribute("type") != "incremental" } ?: return null
        val url = whole.getAttribute("url")
        if (!isContentUrl(url)) return null
        return GamePatch(
            version = last.getAttribute("version"),
            url = url,
            size = whole.getAttribute("size").toLongOrNull() ?: -1L,
            title = last.getElementsByTagName("title").item(0)?.textContent?.trim().orEmpty(),
        )
    }

    private fun isContentUrl(url: String): Boolean = runCatching {
        val parsed = URL(url)
        parsed.protocol in setOf("http", "https") && parsed.host.lowercase().endsWith(CONTENT_DOMAIN) && parsed.path.endsWith(".pkg")
    }.getOrDefault(false)

    /** "01.02" against "01.10", part by part; what is not a number counts as 0. */
    fun compareVersions(a: String, b: String): Int {
        val left = a.split('.').map { it.trim().toIntOrNull() ?: 0 }
        val right = b.split('.').map { it.trim().toIntOrNull() ?: 0 }
        for (i in 0 until maxOf(left.size, right.size)) {
            val order = left.getOrElse(i) { 0 }.compareTo(right.getOrElse(i) { 0 })
            if (order != 0) return order
        }
        return 0
    }
}

/**
 * The console's system downloader brings a game's newest update together with the game ("Install game and
 * patch" in PKGj queues the game alone and relies on it). So a game installed for the guest's downloader is
 * followed by its update, as a task of its own: it is seen in the transfers and installed over the game.
 * Without a network the question stays open and is asked again later.
 */
internal object GuestGamePatches {
    private const val TAG = "GuestGamePatches"
    private const val TIMEOUT_MS = 15_000
    private const val MAX_XML_BYTES = 1 shl 20

    /** Asks for the update of the game that task [key] installed and queues it. */
    fun check(context: Context, key: String) {
        val entry = GuestDownloads.record(context, key) ?: return
        val now = System.currentTimeMillis()
        if (!GuestTransferLogic.isPatchCheckDue(entry, now)) return
        val answer = runCatching { fetch(entry.titleId) }.onFailure { Log.w(TAG, "${entry.titleId}: cannot ask for updates", it) }
        if (answer.isFailure) {
            val answered = answer.exceptionOrNull() is RefusedException
            GuestDownloads.updateRecord(context, key) { GuestTransferLogic.failedPatchCheck(it, answered, now) }
            return
        }
        val patch = GamePatchIndex.newest(answer.getOrThrow(), entry.titleId)
        val installed = VitaSfoParser.parse(File(EmulatorStorage.vitaRoot(context), "ux0/app/${entry.titleId}/sce_sys/param.sfo")).version.orEmpty()
        val wanted = patch != null && GamePatchIndex.compareVersions(patch.version, installed) > 0
        if (wanted && !GuestDownloads.downloadPatch(context, entry, patch!!)) {
            GuestDownloads.updateRecord(context, key) { GuestTransferLogic.failedPatchCheck(it, answered = true, now) }
            return
        }
        GuestDownloads.updateRecord(context, key) { it.copy(patchChecksLeft = 0, patchCheckedAtMs = now) }
        Log.i(TAG, "${entry.titleId} $installed: ${if (wanted) "update ${patch?.version} queued" else "no newer update"}")
    }

    /** The server answered, but not with a list. */
    private class RefusedException(message: String) : java.io.IOException(message)

    /** The list as text, "" when the title has none; throws when the server could not be asked. */
    private fun fetch(titleId: String): String {
        val url = GamePatchIndex.url(titleId) ?: return ""
        val connection = URL(url).openConnection() as HttpURLConnection
        try {
            connection.connectTimeout = TIMEOUT_MS
            connection.readTimeout = TIMEOUT_MS
            connection.instanceFollowRedirects = false
            return when (val code = connection.responseCode) {
                HttpURLConnection.HTTP_OK -> connection.inputStream.use { stream ->
                    val bytes = java.io.ByteArrayOutputStream()
                    val buffer = ByteArray(16 * 1024)
                    while (true) {
                        val n = stream.read(buffer)
                        if (n < 0) break
                        bytes.write(buffer, 0, n)
                        if (bytes.size() > MAX_XML_BYTES) throw RefusedException("the update list is too long")
                    }
                    bytes.toString("UTF-8")
                }
                HttpURLConnection.HTTP_NOT_FOUND -> ""
                else -> throw RefusedException("HTTP $code")
            }
        } finally {
            connection.disconnect()
        }
    }
}
