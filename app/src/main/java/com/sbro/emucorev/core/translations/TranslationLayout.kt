// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.translations

import java.io.File
import java.io.IOException

/** The files of one title inside an archive: the layers lie one over the other, the last wins. */
internal data class TranslationPart(val titleId: String, val layers: List<File>, val addcont: List<File>)

internal data class TranslationContent(val parts: List<TranslationPart>, val needsPlugin: Boolean)

internal enum class TranslationFailure {
    NOTHING_FOUND, OTHER_GAME, UNSUPPORTED_ARCHIVE, ENCRYPTED_ARCHIVE, DELTA_PATCH, UNSAFE_ARCHIVE, NO_SPACE, TOO_BIG, NOT_READABLE,
    CHECKSUM, NETWORK, RUNNING, FAILED
}

internal class TranslationException(val failure: TranslationFailure, message: String, cause: Throwable? = null) : IOException(message, cause)

/** A translation that lies ready for [TranslationStore.install]. */
internal data class PreparedTranslation(
    val files: Int,
    val bytes: Long,
    /** The archive was made for this other release of the game, but its files are the ones of the game. */
    val madeFor: String?,
    val needsPlugin: Boolean
)

/**
 * Finds a translation in an unpacked archive. Authors pack them in every way: rePatch/<title id>/…, <title id>/…,
 * app/<title id>/…, with the additional content beside, or only the files as they lie in the game. The last kind is
 * recognised by the files of the game itself.
 */
internal object TranslationLayout {
    // every game sold for the PS Vita is PCSx or PCSx's sample; a folder of data is never called so
    private val titleFolder = Regex("""^(PC[A-Z]{2}\d{5})(?![A-Za-z0-9]).*$""", RegexOption.IGNORE_CASE)
    private val documents = setOf("txt", "url", "nfo", "pdf", "doc", "docx", "rtf", "html", "htm", "md", "diz", "lnk")
    private val rubbish = setOf("thumbs.db", "desktop.ini", "__macosx")
    private const val MAX_DEPTH = 8

    fun titleIdOf(folder: String): String? = titleFolder.matchEntire(folder)?.groupValues?.get(1)?.uppercase()

    fun read(root: File): TranslationContent {
        val layers = linkedMapOf<String, MutableList<Pair<Int, File>>>()
        val addcont = linkedMapOf<String, MutableList<File>>()
        var plugin = false

        fun visit(directory: File, place: String, depth: Int) {
            directory.listFiles().orEmpty().sortedBy { it.name.lowercase() }.forEach { entry ->
                val name = entry.name.lowercase()
                if (!entry.isDirectory) {
                    if (name.endsWith(".skprx") || name.endsWith(".suprx")) plugin = true
                    return@forEach
                }
                if (name in rubbish || depth >= MAX_DEPTH) return@forEach
                val titleId = titleIdOf(entry.name)
                when {
                    titleId == null -> visit(entry, if (name in PLACES || name in ADDCONT_PLACES) name else place, depth + 1)
                    // rePatch/<id>/PCSB…: a title is never inside a title, so whatever is below is its own
                    place in ADDCONT_PLACES -> addcont.getOrPut(titleId, ::mutableListOf).add(entry)
                    else -> layers.getOrPut(titleId, ::mutableListOf).add((PLACES[place] ?: PLACES.getValue("repatch")) to entry)
                }
            }
        }
        visit(root, "", 0)

        val parts = (layers.keys + addcont.keys).distinct().map { id ->
            TranslationPart(id, layers[id].orEmpty().sortedBy { it.first }.map { it.second }, addcont[id].orEmpty())
        }
        return TranslationContent(parts, plugin)
    }

    /**
     * Moves what belongs to [titleId] from the unpacked archive [root] to [prepared]. [gameFiles] are the files of the
     * installed game, relative and in small letters.
     */
    fun prepare(root: File, titleId: String, gameFiles: Set<String>, prepared: File): PreparedTranslation {
        val content = read(root)
        val own = content.parts.firstOrNull { it.titleId.equals(titleId, ignoreCase = true) }
        val target = File(prepared, TranslationStore.LAYER)
        val targetAddcont = File(prepared, TranslationStore.ADDCONT)
        var madeFor: String? = null

        if (own != null) {
            own.layers.forEach { moveInto(it, target, gameFiles) }
            own.addcont.forEach { moveInto(it, targetAddcont, null) }
        } else if (content.parts.isNotEmpty()) {
            // The same game of another region has the same files more often than not.
            val fitting = content.parts.filter { it.layers.isNotEmpty() }
                .map { part -> part to part.layers.sumOf { layer -> relativeFiles(layer).count { it in gameFiles } } }
                .filter { it.second > 0 }.maxByOrNull { it.second }?.first
                ?: throw TranslationException(TranslationFailure.OTHER_GAME, content.parts.joinToString { it.titleId })
            madeFor = fitting.titleId
            fitting.layers.forEach { moveInto(it, target, gameFiles) }
        } else {
            val start = findGameRoot(root, gameFiles)
                ?: throw TranslationException(TranslationFailure.NOTHING_FOUND, "No file of the game in the archive")
            moveInto(start, target, gameFiles)
        }

        val files = prepared.walkTopDown().filter(File::isFile).toList()
        if (files.isEmpty()) throw TranslationException(TranslationFailure.NOTHING_FOUND, "The archive has no files for $titleId")
        return PreparedTranslation(files.size, files.sumOf(File::length), madeFor, content.needsPlugin)
    }

    /** The folder of the archive that lies like the game: the one with the most files the game has too. */
    private fun findGameRoot(root: File, gameFiles: Set<String>): File? {
        val score = linkedMapOf<File, Int>()
        root.walkTopDown().filter(File::isFile).forEach { file ->
            var start: File? = file.parentFile
            while (start != null) {
                if (file.relativeTo(start).invariantSeparatorsPath.lowercase() in gameFiles) score.merge(start, 1, Int::plus)
                if (start == root) break
                start = start.parentFile
            }
        }
        return score.entries.maxWithOrNull(compareBy({ it.value }, { -it.key.path.length }))?.key
    }

    private fun relativeFiles(root: File): List<String> =
        root.walkTopDown().filter(File::isFile).map { it.relativeTo(root).invariantSeparatorsPath.lowercase() }.toList()

    private fun moveInto(source: File, target: File, gameFiles: Set<String>?) {
        source.walkTopDown().onEnter { it == source || !isLeftOut(it) }.filter(File::isFile).toList().forEach { file ->
            val relative = file.relativeTo(source).invariantSeparatorsPath
            if (isLeftOut(file) || isIdentity(relative)) return@forEach
            // "readme.txt" beside the files is for the player, unless the game itself has such a file
            val forThePlayer = file.parentFile == source && file.extension.lowercase() in documents &&
                gameFiles != null && relative.lowercase() !in gameFiles
            if (forThePlayer) return@forEach
            val place = File(target, relative)
            if (place.parentFile?.let { it.isDirectory || it.mkdirs() } != true || (place.exists() && !place.delete()) || !file.renameTo(place)) {
                throw TranslationException(TranslationFailure.FAILED, "Could not move $relative")
            }
        }
    }

    private fun isLeftOut(file: File) = file.name.startsWith(".") || file.name.lowercase() in rubbish

    /** Which game it is stays the game's own; the core does not read these from a translation either. */
    private fun isIdentity(relative: String): Boolean = relative.lowercase().let {
        it == "sce_sys/param.sfo" || it == "sce_sys/keystone" || it.startsWith("sce_sys/package/")
    }

    // what wins when an archive has several: an update lies over the game, rePatch over both
    private val PLACES = mapOf("app" to 0, "patch" to 1, "repatch" to 2)
    private val ADDCONT_PLACES = setOf("addcont", "readdcont", "dlc")
}
