// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.tv

import java.io.File
import java.io.InputStream
import java.io.RandomAccessFile

/**
 * Where files received over Wi-Fi land. A file grows as a `.part` beside its final name and gets that name
 * only when it is complete, so a broken transfer never looks like a game and can go on where it stopped.
 */
class TvTransferStore(private val folder: File) {

    sealed interface Result {
        data class Partial(val received: Long) : Result
        data class Done(val file: File) : Result

        /** The sender and the file disagree about how much has arrived; [received] is the truth. */
        data class WrongOffset(val received: Long) : Result
        data object NoSpace : Result
        data object BadName : Result
    }

    fun received(path: String): Long? = target(path)?.let { part(it).length() }

    /** Writes [length] bytes of [body] at [offset] of a file that is [total] bytes long in the end. */
    fun write(path: String, offset: Long, length: Long, total: Long, body: InputStream, onBytes: (Long) -> Unit = {}): Result {
        val target = target(path) ?: return Result.BadName
        if (offset < 0 || length < 0 || total < 0 || length > total - offset) return Result.WrongOffset(part(target).length())
        val part = part(target)
        // A new file replaces what an earlier transfer of the same name left behind.
        if (offset == 0L) part.delete()
        val present = part.length()
        if (present != offset) return Result.WrongOffset(present)
        val directory = target.parentFile ?: return Result.BadName
        if (!directory.isDirectory && !directory.mkdirs()) return Result.BadName
        if (directory.usableSpace < total - offset + SPARE_BYTES) return Result.NoSpace
        RandomAccessFile(part, "rw").use { output ->
            output.seek(offset)
            val buffer = ByteArray(BUFFER_BYTES)
            var left = length
            while (left > 0) {
                val read = body.read(buffer, 0, minOf(left, buffer.size.toLong()).toInt())
                if (read < 0) return Result.Partial(output.filePointer)
                output.write(buffer, 0, read)
                left -= read
                onBytes(output.filePointer)
            }
        }
        if (part.length() < total) return Result.Partial(part.length())
        val done = freeName(directory, target.name)
        return if (part.renameTo(done)) Result.Done(done) else Result.Partial(part.length())
    }

    private fun part(target: File) = File(target.parentFile, target.name + PART_SUFFIX)

    /** The file for a name or a relative path from a chosen folder; never outside [folder]. */
    private fun target(path: String): File? {
        val names = path.split('/', '\\').filter { it.isNotBlank() }
        if (names.isEmpty() || names.size > MAX_DEPTH) return null
        val clean = names.map { cleanName(it) ?: return null }
        return clean.fold(folder) { parent, name -> File(parent, name) }
    }

    companion object {
        const val PART_SUFFIX = ".emucorev-part"
        private const val MAX_DEPTH = 8
        private const val MAX_NAME_BYTES = 200
        private const val SPARE_BYTES = 32L * 1024 * 1024
        private const val BUFFER_BYTES = 256 * 1024
        private const val FORBIDDEN = "\\/:*?\"<>|"

        /** A name every file system takes, or null when nothing usable is left of it. */
        fun cleanName(name: String): String? {
            val leaf = name.substringAfterLast('/').substringAfterLast('\\')
            val clean = leaf.map { if (it in FORBIDDEN || it.isISOControl()) '_' else it }.joinToString("")
                .trim().trimStart('.').trimEnd('.', ' ')
            if (clean.isBlank()) return null
            if (clean.toByteArray().size <= MAX_NAME_BYTES) return clean
            val extension = clean.substringAfterLast('.', "").takeIf { it.length in 1..10 }?.let { ".$it" }.orEmpty()
            var stem = clean.removeSuffix(extension)
            while (stem.isNotEmpty() && (stem + extension).toByteArray().size > MAX_NAME_BYTES) {
                stem = stem.dropLast(if (stem.last().isLowSurrogate()) 2 else 1)
            }
            return (stem + extension).takeIf { stem.isNotBlank() }
        }

        /** [name] in [folder], numbered when it is taken. */
        fun freeName(folder: File, name: String): File {
            val first = File(folder, name)
            if (!first.exists()) return first
            val extension = name.substringAfterLast('.', "").let { if (it.isEmpty()) "" else ".$it" }
            val stem = name.removeSuffix(extension)
            return generateSequence(2) { it + 1 }.map { File(folder, "$stem ($it)$extension") }.first { !it.exists() }
        }
    }
}
