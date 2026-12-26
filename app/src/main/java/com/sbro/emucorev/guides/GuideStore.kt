// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.guides

import android.content.Context
import android.net.Uri
import android.provider.OpenableColumns
import java.io.File
import java.security.MessageDigest
import org.json.JSONArray
import org.json.JSONObject

/** A walkthrough of a game and the place where the player stopped reading. */
internal data class Guide(
    val id: String,
    val name: String,
    val kind: Kind,
    /** Null: chosen automatically. */
    val charset: String? = null,
    /** The first line, or page, on the screen, and how far it is scrolled out in thousandths of its height. */
    val position: Int = 0,
    val offset: Int = 0,
    /** How much of it is read. */
    val percent: Int = 0,
    val openedAt: Long = 0
) {
    enum class Kind { TEXT, HTML, PDF }
}

/**
 * The walkthroughs of one game. The files are copied into the app: a file from a cloud or a memory card
 * would not open again later.
 */
internal class GuideStore(private val context: Context, gameKey: String) {
    private val folder = File(File(context.filesDir, "guides"), folderName(gameKey))
    private val index = File(folder, "guides.json")

    /** The last read first. */
    fun list(): List<Guide> = synchronized(LOCK) { runCatching {
        val array = JSONArray(index.readText())
        List(array.length()) { read(array.getJSONObject(it)) }
    }.getOrDefault(emptyList()) }.filter { file(it).isFile }.sortedByDescending { it.openedAt }

    fun file(guide: Guide): File = File(folder, guide.id)

    sealed interface Added {
        data class Ok(val guide: Guide) : Added
        data object TooLarge : Added
        data object Unreadable : Added
    }

    fun add(uri: Uri): Added {
        val name = displayName(uri)
        folder.mkdirs()
        val id = java.util.UUID.randomUUID().toString()
        val target = File(folder, id)
        val copied = runCatching {
            context.contentResolver.openInputStream(uri)!!.use { input ->
                target.outputStream().use { output ->
                    val buffer = ByteArray(64 * 1024)
                    var total = 0L
                    while (true) {
                        val read = input.read(buffer)
                        if (read < 0) break
                        total += read
                        if (total > MAX_BYTES) return@runCatching false
                        output.write(buffer, 0, read)
                    }
                }
            }
            true
        }.getOrNull()
        if (copied != true) {
            target.delete()
            return if (copied == false) Added.TooLarge else Added.Unreadable
        }
        val head = target.inputStream().use { input -> ByteArray(4096).let { it.copyOf(input.read(it).coerceAtLeast(0)) } }
        val kind = kindOf(name, head)
        if (kind == null || (kind != Guide.Kind.PDF && target.length() > MAX_TEXT_BYTES)) {
            target.delete()
            return if (kind == null) Added.Unreadable else Added.TooLarge
        }
        val guide = Guide(id, name.substringBeforeLast('.', name).ifBlank { name }, kind, openedAt = System.currentTimeMillis())
        synchronized(LOCK) { save(list() + guide) }
        return Added.Ok(guide)
    }

    fun update(guide: Guide) = synchronized(LOCK) { save(list().map { if (it.id == guide.id) guide else it }) }

    fun delete(guide: Guide) = synchronized(LOCK) {
        file(guide).delete()
        save(list().filter { it.id != guide.id })
    }

    private fun save(guides: List<Guide>) {
        folder.mkdirs()
        val temporary = File(folder, "guides.tmp")
        temporary.writeText(JSONArray(guides.map(::write)).toString())
        if (!temporary.renameTo(index)) {
            index.delete()
            temporary.renameTo(index)
        }
    }

    private fun write(guide: Guide) = JSONObject()
        .put("id", guide.id).put("name", guide.name).put("kind", guide.kind.name).put("charset", guide.charset)
        .put("position", guide.position).put("offset", guide.offset).put("percent", guide.percent).put("openedAt", guide.openedAt)

    private fun read(json: JSONObject) = Guide(
        id = File(json.getString("id")).name,
        name = json.getString("name"),
        kind = Guide.Kind.valueOf(json.getString("kind")),
        charset = json.optString("charset").ifBlank { null },
        position = json.optInt("position"),
        offset = json.optInt("offset"),
        percent = json.optInt("percent"),
        openedAt = json.optLong("openedAt")
    )

    private fun displayName(uri: Uri): String = runCatching {
        context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)
            ?.use { if (it.moveToFirst()) it.getString(0) else null }
    }.getOrNull() ?: uri.lastPathSegment?.substringAfterLast('/').orEmpty()

    companion object {
        /** The place of a reader that has just closed is still being written when another one opens. */
        private val LOCK = Any()
        private const val MAX_BYTES = 200L * 1024 * 1024
        private const val MAX_TEXT_BYTES = 16L * 1024 * 1024

        fun folderName(gameKey: String): String =
            MessageDigest.getInstance("SHA-256").digest(gameKey.trim().lowercase().toByteArray()).take(12).joinToString("") { "%02x".format(it) }

        /** By content rather than by name; null for what is no text at all, such as a picture or an archive. */
        fun kindOf(name: String, head: ByteArray): Guide.Kind? {
            val start = String(head, 0, minOf(head.size, 1024), Charsets.ISO_8859_1)
            val extension = name.substringAfterLast('.', "").lowercase()
            val wide = head.size >= 2 && (head[0].toInt() and 0xFF) + (head[1].toInt() and 0xFF) == 0xFF + 0xFE
            return when {
                "%PDF-" in start -> Guide.Kind.PDF
                head.isEmpty() || (!wide && head.any { it.toInt() == 0 }) -> null
                start.startsWith("PK\u0003\u0004") || start.startsWith("Rar!") || start.startsWith("{\\rtf") -> null
                extension == "htm" || extension == "html" || start.contains("<html", ignoreCase = true) -> Guide.Kind.HTML
                else -> Guide.Kind.TEXT
            }
        }
    }
}
