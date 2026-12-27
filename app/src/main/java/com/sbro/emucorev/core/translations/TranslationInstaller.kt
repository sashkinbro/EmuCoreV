// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.translations

import com.sbro.emucorev.core.InstallerArchiveNativeFailure
import com.sbro.emucorev.core.InstallerArchiveSafety
import com.sbro.emucorev.core.InstallerExpansionLimits
import com.sbro.emucorev.core.NativeArchiveExpander
import java.io.Closeable
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.net.HttpURLConnection
import java.security.MessageDigest

/** An archive or a folder unpacked beside the games, before it is known which game it goes to. */
internal class UnpackedTranslation(val root: File, private val staging: File) : Closeable {
    /** The titles named in it; empty when only the files of a game lie there. */
    val titleIds: List<String> by lazy { TranslationLayout.read(root).parts.map { it.titleId } }
    val prepared: File get() = File(staging, "prepared")

    override fun close() {
        staging.deleteRecursively()
    }
}

/** A file of the folder the user chose; [path] begins with the name of that folder. */
internal class ChosenFile(val path: String, val size: Long, val open: () -> InputStream?)

/** Steps from a file, a folder or the catalogue to a translation in the [store]. The files of the game are only read. */
internal class TranslationInstaller(
    private val store: TranslationStore,
    private val unpack: (File, File) -> Unit = { archive, target -> NativeArchiveExpander.expand(archive, target, LIMITS) },
    private val room: () -> Long = store::room,
    private val open: (String) -> HttpURLConnection = TranslationCatalogRepository.Companion::connect
) {
    fun unpackArchive(archive: File): UnpackedTranslation = staged { root ->
        checkKind(archive)
        expand(archive, root)
        unpackInner(root)
    }

    /** Nothing is copied before it is known that the folder is a translation by its size and that there is room for it. */
    fun unpackFolder(files: Sequence<ChosenFile>): UnpackedTranslation {
        val chosen = mutableListOf<ChosenFile>()
        var bytes = 0L
        files.forEach { file ->
            chosen += file
            bytes += file.size
            // someone chose all the downloads or the whole storage: stop looking at once
            if (bytes > MAX_FOLDER || chosen.size > MAX_FILES) throw TranslationException(TranslationFailure.TOO_BIG, "$bytes bytes, ${chosen.size} files")
        }
        if (chosen.isEmpty()) throw TranslationException(TranslationFailure.NOTHING_FOUND, "The folder is empty")
        requireRoom(bytes)
        return staged { root ->
            chosen.forEach { file ->
                val place = File(root, file.path)
                if (place.parentFile?.let { it.isDirectory || it.mkdirs() } != true) throw IOException("No folder for $place")
                val input = file.open() ?: throw TranslationException(TranslationFailure.NOT_READABLE, file.path)
                input.use { from -> place.outputStream().use { from.copyTo(it, 1 shl 16) } }
            }
            unpackInner(root)
        }
    }

    fun requireRoom(bytes: Long) {
        if (bytes + SPARE_ROOM > room()) throw TranslationException(TranslationFailure.NO_SPACE, "$bytes bytes do not fit")
    }

    fun install(unpacked: UnpackedTranslation, titleId: String, gameFolder: File, note: TranslationNote): PreparedTranslation {
        val prepared = unpacked.prepared
        prepared.deleteRecursively()
        if (!prepared.mkdirs()) throw IOException("No folder $prepared")
        val result = TranslationLayout.prepare(unpacked.root, titleId, filesOfGame(gameFolder), prepared)
        store.install(titleId, prepared, note.copy(files = result.files, bytes = result.bytes))
        return result
    }

    fun download(file: TranslationPackage, target: File, onProgress: (Float) -> Unit) {
        requireRoom(file.size)
        val digest = MessageDigest.getInstance("SHA-256")
        val connection = try {
            open(file.url)
        } catch (error: IOException) {
            throw TranslationException(TranslationFailure.NETWORK, "No connection", error)
        }
        try {
            if (connection.responseCode !in 200..299) throw IOException("HTTP ${connection.responseCode}")
            val total = connection.contentLengthLong.takeIf { it > 0 } ?: file.size
            var copied = 0L
            connection.inputStream.use { input ->
                target.outputStream().use { output ->
                    val buffer = ByteArray(1 shl 16)
                    while (true) {
                        val read = input.read(buffer)
                        if (read < 0) break
                        output.write(buffer, 0, read)
                        digest.update(buffer, 0, read)
                        copied += read
                        if (copied > MAX_DOWNLOAD) throw IOException("The package is too large")
                        if (total > 0) onProgress((copied.toFloat() / total).coerceIn(0f, 1f))
                    }
                }
            }
        } catch (error: IOException) {
            target.delete()
            throw TranslationException(TranslationFailure.NETWORK, "The package did not arrive", error)
        } finally {
            connection.disconnect()
        }
        if (digest.digest().joinToString("") { "%02x".format(it) } != file.sha256.lowercase()) {
            target.delete()
            throw TranslationException(TranslationFailure.CHECKSUM, "The package is not the one of the catalogue")
        }
    }

    private inline fun staged(fill: (File) -> Unit): UnpackedTranslation {
        val staging = store.newStaging()
        try {
            val root = File(staging, "unpacked")
            fill(root)
            return UnpackedTranslation(root, staging)
        } catch (error: Throwable) {
            staging.deleteRecursively()
            throw error
        }
    }

    private fun checkKind(archive: File) {
        if (!archive.canRead()) throw TranslationException(TranslationFailure.NOT_READABLE, "$archive does not open")
        if (InstallerArchiveSafety.detectContainerFormat(archive) != null) return
        val start = archive.inputStream().use { input -> ByteArray(3).also { input.read(it) } }
        val delta = start.contentEquals(byteArrayOf(0xD6.toByte(), 0xC3.toByte(), 0xC4.toByte()))
        throw TranslationException(if (delta) TranslationFailure.DELTA_PATCH else TranslationFailure.UNSUPPORTED_ARCHIVE, archive.name)
    }

    /** An archive that only wraps others, as "for EU.zip" and "for US.zip" in one, is opened one level deeper. */
    private fun unpackInner(root: File) {
        if (TranslationLayout.read(root).parts.isNotEmpty()) return
        val inner = root.walkTopDown().filter { it.isFile && it.extension.lowercase() in ARCHIVES }
            .filter { InstallerArchiveSafety.detectContainerFormat(it) != null }.take(MAX_INNER).toList()
        inner.forEachIndexed { index, archive ->
            // the name of the archive may be the only place that says which game it is for
            val name = TranslationLayout.titleIdOf(archive.nameWithoutExtension) ?: "inner"
            expand(archive, File(root, "inner-$index/$name"))
            archive.delete()
        }
    }

    private fun expand(archive: File, target: File) {
        // the unpacker makes the folder itself and refuses one that is there already
        target.parentFile?.mkdirs()
        try {
            unpack(archive, target)
        } catch (error: InstallerArchiveNativeFailure) {
            throw TranslationException(
                when (error.status) {
                    NativeArchiveExpander.ENCRYPTED_ARCHIVE -> TranslationFailure.ENCRYPTED_ARCHIVE
                    NativeArchiveExpander.UNSAFE_PATH, NativeArchiveExpander.LINK_OR_SPECIAL_ENTRY,
                    NativeArchiveExpander.DUPLICATE_ENTRY, NativeArchiveExpander.ENTRY_LIMIT,
                    NativeArchiveExpander.EXPANDED_BYTES_LIMIT -> TranslationFailure.UNSAFE_ARCHIVE
                    NativeArchiveExpander.INSUFFICIENT_SPACE -> TranslationFailure.NO_SPACE
                    NativeArchiveExpander.UNSUPPORTED_FORMAT, NativeArchiveExpander.MALFORMED_ARCHIVE,
                    NativeArchiveExpander.DECODER_MEMORY_LIMIT -> TranslationFailure.UNSUPPORTED_ARCHIVE
                    else -> TranslationFailure.FAILED
                },
                archive.name, error
            )
        }
    }

    companion object {
        private const val MAX_DOWNLOAD = 4L * 1024 * 1024 * 1024
        private const val MAX_FOLDER = 4L * 1024 * 1024 * 1024
        private const val MAX_FILES = 50_000
        private const val SPARE_ROOM = 64L * 1024 * 1024
        private const val MAX_INNER = 6
        private val ARCHIVES = setOf("zip", "7z", "rar", "vpk")
        private val LIMITS = InstallerExpansionLimits(maxExpandedBytes = 8L * 1024 * 1024 * 1024)

        fun filesOfGame(folder: File): Set<String> =
            folder.walkTopDown().filter(File::isFile).mapTo(HashSet()) { it.relativeTo(folder).invariantSeparatorsPath.lowercase() }

        /** The same archive installed again takes the place of its older self. */
        fun idOfFile(name: String): String {
            val plain = name.substringBeforeLast('.').lowercase().replace(Regex("[^a-z0-9]+"), "-").trim('-').take(60)
            val mark = MessageDigest.getInstance("SHA-256").digest(name.toByteArray()).take(4).joinToString("") { "%02x".format(it) }
            return listOf("file", plain, mark).filter(String::isNotEmpty).joinToString("-")
        }
    }
}
