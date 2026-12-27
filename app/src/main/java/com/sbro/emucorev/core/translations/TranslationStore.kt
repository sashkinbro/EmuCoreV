// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.translations

import com.sbro.emucorev.core.AtomicTextFile
import com.sbro.emucorev.core.TitleIds
import kotlinx.serialization.Serializable
import kotlinx.serialization.json.Json
import java.io.File
import java.io.IOException
import java.util.UUID

/** What the app remembers about a translation, kept inside its own folder. */
@Serializable
internal data class TranslationNote(
    val id: String,
    val name: String = "",
    val language: String = "",
    val version: String = "",
    val authors: String = "",
    val page: String = "",
    val catalogId: String = "",
    val files: Int = 0,
    val bytes: Long = 0
)

data class InstalledTranslation(
    val titleId: String,
    val id: String,
    val name: String,
    val language: String,
    val version: String,
    val authors: String,
    val page: String,
    val catalogId: String,
    val files: Int,
    val bytes: Long,
    val active: Boolean,
    /** Put there by hand, as on the console: the app knows nothing but its files. */
    val byHand: Boolean
)

/**
 * The translations on the storage. The one a game uses lies where the console's rePatch plugin has it,
 * ux0:rePatch/<title> and ux0:reAddcont/<title>, and the core reads it over the game; the files of the game are
 * never touched. The others wait in ux0:rePatch/.off/<title>/<id>. Switching is a rename, not a copy.
 */
internal class TranslationStore(private val ux0: File) {
    private val layers = File(ux0, "rePatch")
    private val addcont = File(ux0, "reAddcont")
    private val shelf = File(layers, SHELF)

    fun list(titleId: String): List<InstalledTranslation> = synchronized(LOCK) {
        val active = active(titleId)
        val waiting = directories(File(shelf, titleId)).filterNot { isRubbish(it.name) }
            .map { read(titleId, it.name, File(it, LAYER), File(it, ADDCONT), active = false) }
        (listOfNotNull(active) + waiting).sortedWith(compareBy({ it.name.lowercase() }, { it.id })) // switching one does not move it
    }

    fun listAll(): Map<String, List<InstalledTranslation>> = synchronized(LOCK) {
        (directories(layers) + directories(addcont) + directories(shelf))
            .map { it.name }.filter(TitleIds::isValid).distinctBy(String::uppercase)
            .associateWith(::list).filterValues { it.isNotEmpty() }
    }

    /** What is free where the translations lie. */
    fun room(): Long = generateSequence(ux0) { it.parentFile }.firstOrNull(File::exists)?.usableSpace ?: 0L

    /** An empty folder on the storage of the games, so that what is prepared in it gets into place by a rename. */
    fun newStaging(): File = synchronized(LOCK) {
        val staging = File(shelf, "$STAGING/${UUID.randomUUID()}")
        if (!staging.mkdirs()) throw IOException("No folder for the translation: $staging")
        staging
    }

    /** What an installation that was killed left behind. */
    fun sweep(olderThanMs: Long, nowMs: Long) = synchronized(LOCK) {
        directories(File(shelf, STAGING)).filter { nowMs - it.lastModified() >= olderThanMs }.forEach { it.deleteRecursively() }
        directories(shelf).filter { TitleIds.isValid(it.name) }.forEach { title ->
            directories(title).filter { isRubbish(it.name) }.forEach { it.deleteRecursively() }
        }
    }

    /**
     * Puts [prepared] (with the folders rePatch and reAddcont) into place as the translation the game uses. One with
     * the same id is replaced, any other is put aside. When it fails, what was there stays.
     */
    fun install(titleId: String, prepared: File, note: TranslationNote) = synchronized(LOCK) {
        requireNames(titleId, note.id)
        AtomicTextFile.write(File(prepared, "$LAYER/$NOTE"), json.encodeToString(TranslationNote.serializer(), note))
        val before = active(titleId)
        val slot = File(shelf, "$titleId/${note.id}")
        val old = File(shelf, "$titleId/${note.id}$REPLACED${UUID.randomUUID()}")
        if (before != null) putAside(titleId, before.id)
        try {
            if (slot.exists()) rename(slot, old)
            rename(prepared, slot)
            putOn(titleId, note.id)
        } catch (error: IOException) {
            slot.deleteRecursively()
            if (old.exists()) old.renameTo(slot)
            if (before != null && File(shelf, "$titleId/${before.id}").exists()) putOn(titleId, before.id)
            throw error
        }
        old.deleteRecursively()
        dropEmptyShelf(titleId)
    }

    /** The game uses [id] from its next start; null: its own files only. */
    fun use(titleId: String, id: String?) = synchronized(LOCK) {
        requireNames(titleId, id ?: "none")
        val before = active(titleId)
        if (before?.id == id) return@synchronized
        if (id != null && !File(shelf, "$titleId/$id").isDirectory) throw IOException("No translation $id for $titleId")
        if (before != null) putAside(titleId, before.id)
        if (id != null) {
            try {
                putOn(titleId, id)
            } catch (error: IOException) {
                if (before != null) putOn(titleId, before.id)
                throw error
            }
        }
        dropEmptyShelf(titleId)
    }

    fun delete(titleId: String, id: String): Boolean = synchronized(LOCK) {
        requireNames(titleId, id)
        if (active(titleId)?.id == id) putAside(titleId, id)
        val slot = File(shelf, "$titleId/$id")
        // out of the list at once, even when a file of it does not go
        val gone = File(shelf, "$titleId/$id$REPLACED${UUID.randomUUID()}")
        val removed = (if (slot.renameTo(gone)) gone else slot).deleteRecursively()
        dropEmptyShelf(titleId)
        removed
    }

    private fun active(titleId: String): InstalledTranslation? {
        val layer = File(layers, titleId)
        val extra = File(addcont, titleId)
        if (!layer.isDirectory && !extra.isDirectory) return null
        return read(titleId, BY_HAND, layer, extra, active = true).takeIf { it.files > 0 || !it.byHand }
    }

    private fun read(titleId: String, fallbackId: String, layer: File, extra: File, active: Boolean): InstalledTranslation {
        val note = readNote(layer)?.takeIf { active || it.id == fallbackId }
        val byHand = note == null || note.id == BY_HAND
        val files = if (byHand) filesOf(layer) + filesOf(extra) else emptyList()
        return InstalledTranslation(
            titleId = titleId,
            id = note?.id ?: fallbackId,
            name = note?.name.orEmpty(),
            language = note?.language.orEmpty(),
            version = note?.version.orEmpty(),
            authors = note?.authors.orEmpty(),
            page = note?.page.orEmpty(),
            catalogId = note?.catalogId.orEmpty(),
            files = if (byHand) files.size else note?.files ?: 0,
            bytes = if (byHand) files.sumOf(File::length) else note?.bytes ?: 0,
            active = active,
            byHand = byHand
        )
    }

    private fun readNote(layer: File): TranslationNote? = runCatching {
        json.decodeFromString(TranslationNote.serializer(), File(layer, NOTE).readText())
    }.getOrNull()?.takeIf { isSafeId(it.id) }

    private fun putAside(titleId: String, id: String) {
        val slot = File(shelf, "$titleId/$id")
        // a second folder put there by hand: the first keeps its place under another name
        if (slot.exists()) rename(slot, File(shelf, "$titleId/$id-${UUID.randomUUID().toString().take(8)}"))
        if (!slot.mkdirs()) throw IOException("No folder $slot")
        val layer = File(layers, titleId)
        val extra = File(addcont, titleId)
        if (layer.isDirectory) rename(layer, File(slot, LAYER))
        try {
            if (extra.isDirectory) rename(extra, File(slot, ADDCONT))
        } catch (error: IOException) {
            File(slot, LAYER).renameTo(layer)
            slot.delete()
            throw error
        }
    }

    private fun putOn(titleId: String, id: String) {
        val slot = File(shelf, "$titleId/$id")
        val layer = File(layers, titleId)
        val extra = File(addcont, titleId)
        if (File(slot, ADDCONT).isDirectory) rename(File(slot, ADDCONT), extra)
        try {
            if (File(slot, LAYER).isDirectory) rename(File(slot, LAYER), layer)
        } catch (error: IOException) {
            if (extra.isDirectory) extra.renameTo(File(slot, ADDCONT))
            throw error
        }
        slot.delete()
    }

    private fun rename(from: File, to: File) {
        // an empty folder in the way is nobody's translation
        if (to.isDirectory && to.list().isNullOrEmpty()) to.delete()
        to.parentFile?.mkdirs()
        if (to.exists() || !from.renameTo(to)) throw IOException("Could not move $from to $to")
    }

    private fun dropEmptyShelf(titleId: String) {
        val title = File(shelf, titleId)
        if (title.list()?.isEmpty() == true) title.delete()
    }

    private fun filesOf(root: File): List<File> =
        root.walkTopDown().onEnter { it == root || !it.name.startsWith(".") }.filter { it.isFile && !it.name.startsWith(".") }.toList()

    private fun directories(parent: File): List<File> = parent.listFiles(File::isDirectory).orEmpty().toList()

    private fun isRubbish(name: String) = REPLACED in name

    private fun requireNames(titleId: String, id: String) {
        require(TitleIds.isValid(titleId)) { "Not a title id" }
        require(isSafeId(id)) { "Not an id of a translation" }
    }

    companion object {
        const val LAYER = "rePatch"
        const val ADDCONT = "reAddcont"
        const val NOTE = ".ecv/translation.json"
        const val BY_HAND = "by-hand"
        private const val SHELF = ".off"
        private const val STAGING = ".staging"
        private const val REPLACED = ".old-"
        private val SAFE_ID = Regex("[A-Za-z0-9][A-Za-z0-9_-]{0,95}")

        // one for the whole app: the manager and the deletion of a game may meet
        private val LOCK = Any()
        private val json = Json { ignoreUnknownKeys = true; encodeDefaults = true }

        fun isSafeId(id: String): Boolean = SAFE_ID.matches(id)
    }
}
