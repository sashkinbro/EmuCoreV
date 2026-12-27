// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data.files

import java.io.File
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.nio.charset.Charset
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.util.UUID
import java.util.concurrent.CancellationException
import java.util.zip.ZipException
import java.util.zip.ZipFile

/** What to do with something whose name is already taken in the folder it goes to. */
enum class FileConflict { REPLACE, KEEP_BOTH }

enum class FileProblem { NO_SPACE, INTO_ITSELF, BAD_NAME, NAME_TAKEN, PROTECTED, BAD_ARCHIVE, FAILED }

class FileProblemException(val problem: FileProblem, cause: Throwable? = null) : IOException(problem.name, cause)

data class AppFileEntry(
    val file: File,
    val isDirectory: Boolean,
    val size: Long,
    val modified: Long,
    /** How many things a folder holds. */
    val children: Int
)

/** How far a piece of work is. [total] is 0 while the size is not known. */
data class FileProgress(val name: String, val done: Long, val total: Long)

/** Reports the progress of one piece of work and stops it once it is cancelled. */
class FileWork(
    private val active: () -> Boolean = { true },
    private val onProgress: (FileProgress) -> Unit = {}
) {
    var total = 0L
    private var done = 0L

    fun step(name: String, bytes: Long = 0) {
        if (!active()) throw CancellationException()
        done += bytes
        onProgress(FileProgress(name, done, total))
    }
}

/**
 * The file manager's work inside the app's own folders, and only there: every path is checked against [roots].
 *
 * What is copied is first written whole into a hidden folder beside the data and then put in its place by
 * renaming, so a copy that was cancelled, or ran out of space, never leaves half a file where the game reads it.
 *
 * [fixed] folders keep their names and places, for the emulator looks for them there; what is in them is free.
 * Nothing changes in the [readOnly] ones, which the app writes itself.
 */
class AppFileStore(
    roots: List<File>,
    fixed: List<File> = emptyList(),
    readOnly: List<File> = emptyList(),
    private val freeSpace: (File) -> Long = File::getUsableSpace
) {
    /** Without those that lie in another one, or a move between the two would have to copy. */
    private val roots = roots.map(File::getCanonicalFile).distinct()
        .let { all -> all.filter { root -> all.none { it != root && root.startsWith(it) } } }
    private val fixed = fixed.map(File::getCanonicalFile)
    private val readOnly = readOnly.map(File::getCanonicalFile)

    fun contains(file: File): Boolean = rootOf(file) != null

    /** Whether files can be put into [folder]. */
    fun canAddTo(folder: File): Boolean {
        val path = folder.canonicalFile
        return contains(path) && readOnly.none { path.startsWith(it) }
    }

    /** Whether [file] itself can be renamed, moved or deleted. */
    fun canChange(file: File): Boolean {
        val path = file.canonicalFile
        if (!contains(path) || roots.any { it.startsWith(path) }) return false
        return readOnly.none { path.startsWith(it) || it.startsWith(path) } && fixed.none { it.startsWith(path) }
    }

    fun list(folder: File): List<AppFileEntry> {
        requireInside(folder)
        return folder.listFiles().orEmpty().filterNot { it.name == STAGING }.map(::entry).sortedWith(ORDER)
    }

    fun entry(file: File): AppFileEntry {
        val directory = file.isDirectory
        return AppFileEntry(
            file = file,
            isDirectory = directory,
            size = if (directory) 0 else file.length(),
            modified = file.lastModified(),
            children = if (directory) file.list().orEmpty().count { it != STAGING } else 0
        )
    }

    /** The [names] that are already taken in [folder]. */
    fun taken(names: List<String>, folder: File): List<String> = names.filter { File(folder, it).exists() }

    fun createFolder(parent: File, name: String): File {
        requireAdd(parent)
        val folder = File(parent, checkedName(name))
        if (folder.exists()) throw FileProblemException(FileProblem.NAME_TAKEN)
        if (!folder.mkdir()) throw FileProblemException(FileProblem.FAILED)
        return folder
    }

    fun rename(file: File, name: String): File {
        requireChange(file)
        val target = File(file.parentFile, checkedName(name))
        if (target.name == file.name) return file
        // Android's shared storage takes "Save" and "save" for one name, so that rename goes through a third one.
        if (target.name.equals(file.name, ignoreCase = true) && target.exists()) {
            val between = File(file.parentFile, ".${UUID.randomUUID()}")
            if (!file.renameTo(between)) throw FileProblemException(FileProblem.FAILED)
            if (target.exists() || !between.renameTo(target)) {
                between.renameTo(file)
                throw FileProblemException(FileProblem.NAME_TAKEN)
            }
            return target
        }
        if (target.exists()) throw FileProblemException(FileProblem.NAME_TAKEN)
        if (!file.renameTo(target)) throw FileProblemException(FileProblem.FAILED)
        return target
    }

    fun delete(files: List<File>, work: FileWork = FileWork()) {
        files.forEach(::requireChange)
        files.forEach { erase(it, work) }
    }

    fun copy(files: List<File>, folder: File, conflict: FileConflict, work: FileWork = FileWork()) {
        requireAdd(folder)
        files.forEach { requireInside(it); requireNotInto(it, folder) }
        work.total = files.sumOf(::sizeOf)
        receive(folder, conflict, work.total) { staging ->
            files.forEach { copyTree(it, File(staging, it.name), work) }
        }
    }

    fun move(files: List<File>, folder: File, conflict: FileConflict, work: FileWork = FileWork()) {
        requireAdd(folder)
        files.forEach { requireChange(it); requireNotInto(it, folder) }
        for (file in files) {
            if (file.parentFile?.canonicalFile == folder.canonicalFile) continue
            work.step(file.name)
            val free = File(folder, file.name)
            if (rootOf(file) == rootOf(folder)) {
                place(file, folder, file.name, conflict)
            } else if (free.exists() || !file.renameTo(free)) {
                // The two folders may lie on different storages, where a rename does not reach.
                copy(listOf(file), folder, conflict, work)
                erase(file, FileWork())
            }
        }
    }

    /**
     * Unpacks a ZIP into [folder]: into a folder with the archive's name, or as it is if the archive already
     * holds everything in one folder.
     */
    fun unzip(archive: File, folder: File, conflict: FileConflict, work: FileWork = FileWork()) {
        requireInside(archive)
        requireAdd(folder)
        openZip(archive).use { zip ->
            val entries = zipEntries(zip)
            work.total = entries.sumOf { (entry, _) -> entry.size.coerceAtLeast(0) }
            val inside = unzippedName(archive, entries.map { it.second })
            receive(folder, conflict, work.total) { staging ->
                for ((entry, path) in entries) {
                    val target = path.fold(if (inside.wrapped) File(staging, inside.name) else staging) { at, name -> File(at, name) }
                    if (entry.isDirectory) {
                        target.mkdirs()
                    } else {
                        target.parentFile?.mkdirs()
                        zip.getInputStream(entry).use { write(it, target, work) }
                    }
                }
            }
        }
    }

    /** The name that unpacking [archive] would take in its folder. */
    fun unzippedName(archive: File): String =
        openZip(archive).use { zip -> unzippedName(archive, zipEntries(zip).map { it.second }).name }

    /**
     * Has [fill] write files into an empty folder and then puts them into [folder]. Whatever goes wrong before
     * that leaves [folder] as it was.
     */
    fun receive(folder: File, conflict: FileConflict, expected: Long, fill: (File) -> Unit) {
        requireAdd(folder)
        val root = rootOf(folder) ?: throw FileProblemException(FileProblem.PROTECTED)
        if (expected + SPACE_MARGIN > freeSpace(root)) throw FileProblemException(FileProblem.NO_SPACE)
        val staging = File(root, "$STAGING/${UUID.randomUUID()}")
        if (!staging.mkdirs()) throw FileProblemException(FileProblem.FAILED)
        try {
            fill(staging)
            staging.listFiles().orEmpty().forEach { place(it, folder, it.name, conflict) }
        } catch (error: FileProblemException) {
            throw error
        } catch (error: IOException) {
            throw FileProblemException(if (freeSpace(root) < SPACE_MARGIN) FileProblem.NO_SPACE else FileProblem.FAILED, error)
        } finally {
            erase(staging, FileWork())
            // Only goes if nothing else is in it.
            File(root, STAGING).delete()
        }
    }

    /** Removes what is left of work that was cut short together with the app. */
    fun clearLeftovers() = roots.forEach { root ->
        File(root, STAGING).takeIf(File::exists)?.let { erase(it, FileWork()) }
    }

    fun write(input: InputStream, target: File, work: FileWork) {
        target.outputStream().use { pump(input, it, target.name, work) }
    }

    fun sizeOf(file: File): Long = when {
        isLink(file) -> 0
        file.isDirectory -> file.listFiles().orEmpty().sumOf(::sizeOf)
        else -> file.length()
    }

    private fun copyTree(source: File, target: File, work: FileWork) {
        if (isLink(source)) return
        if (source.isDirectory) {
            if (!target.mkdirs()) throw IOException("Unable to create a folder")
            source.listFiles().orEmpty().filterNot { it.name == STAGING }.forEach { copyTree(it, File(target, it.name), work) }
        } else {
            source.inputStream().use { write(it, target, work) }
        }
        target.setLastModified(source.lastModified())
    }

    /** Puts [source] into [folder] by renaming. A folder joins the one that is there; a file takes its place. */
    private fun place(source: File, folder: File, name: String, conflict: FileConflict) {
        requireAdd(folder)
        val target = File(folder, name)
        when {
            !target.exists() -> renameInto(source, target)
            conflict == FileConflict.KEEP_BOTH -> renameInto(source, freeName(target))
            source.isDirectory && target.isDirectory -> {
                source.listFiles().orEmpty().forEach { place(it, target, it.name, conflict) }
                source.delete()
            }
            // A file never takes the place of a whole folder, nor a folder that of a file.
            source.isDirectory || target.isDirectory -> renameInto(source, freeName(target))
            else -> {
                requireChange(target)
                Files.move(source.toPath(), target.toPath(), StandardCopyOption.REPLACE_EXISTING)
            }
        }
    }

    private fun renameInto(source: File, target: File) {
        if (!source.renameTo(target)) throw FileProblemException(FileProblem.FAILED)
    }

    private fun erase(file: File, work: FileWork) {
        work.step(file.name)
        // A link goes itself; what it points to stays.
        if (!isLink(file) && file.isDirectory) file.listFiles().orEmpty().forEach { erase(it, work) }
        if (!file.delete() && file.exists()) throw FileProblemException(FileProblem.FAILED)
    }

    private fun isLink(file: File) = Files.isSymbolicLink(file.toPath())

    private fun rootOf(file: File): File? {
        val path = file.canonicalFile
        return roots.filter { path.startsWith(it) }.maxByOrNull { it.path.length }
    }

    private fun requireInside(file: File) {
        if (!contains(file)) throw FileProblemException(FileProblem.PROTECTED)
    }

    private fun requireAdd(folder: File) {
        if (!canAddTo(folder)) throw FileProblemException(FileProblem.PROTECTED)
    }

    private fun requireChange(file: File) {
        if (!canChange(file)) throw FileProblemException(FileProblem.PROTECTED)
    }

    private fun requireNotInto(file: File, folder: File) {
        if (file.isDirectory && folder.canonicalFile.startsWith(file.canonicalFile)) {
            throw FileProblemException(FileProblem.INTO_ITSELF)
        }
    }

    private class Unzipped(val name: String, val wrapped: Boolean)

    private fun unzippedName(archive: File, paths: List<List<String>>): Unzipped {
        val tops = paths.map { it.first() }.distinct()
        val single = tops.singleOrNull()?.takeIf { paths.any { path -> path.size > 1 } }
        return if (single != null) Unzipped(single, false) else Unzipped(usableName(archive.nameWithoutExtension), true)
    }

    private fun openZip(archive: File): ZipFile = try {
        val zip = ZipFile(archive)
        // The names are only read, and only fail, when they are asked for.
        try {
            zip.also { it.entries().asSequence().forEach { entry -> entry.name } }
        } catch (_: IllegalArgumentException) {
            zip.close()
            ZipFile(archive, OLD_ZIP_NAMES)
        }
    } catch (error: IllegalArgumentException) {
        reopenOld(archive, error)
    } catch (error: ZipException) {
        if (error.message.orEmpty().contains("entry name", ignoreCase = true)) reopenOld(archive, error)
        else throw FileProblemException(FileProblem.BAD_ARCHIVE, error)
    } catch (error: IOException) {
        throw FileProblemException(FileProblem.BAD_ARCHIVE, error)
    }

    private fun reopenOld(archive: File, cause: Throwable): ZipFile = try {
        ZipFile(archive, OLD_ZIP_NAMES)
    } catch (_: Exception) {
        throw FileProblemException(FileProblem.BAD_ARCHIVE, cause)
    }

    private fun zipEntries(zip: ZipFile) = zip.entries().asSequence()
        .map { it to zipPath(it.name) }
        .filter { (_, path) -> path.isNotEmpty() && path.first() != "__MACOSX" }
        .toList()
        .ifEmpty { throw FileProblemException(FileProblem.BAD_ARCHIVE) }

    /** The parts of a path in an archive. One that climbs out of its folder makes the whole archive unfit. */
    private fun zipPath(name: String): List<String> = name.replace('\\', '/').split('/')
        .filter { it.isNotEmpty() && it != "." }
        .map { if (it == "..") throw FileProblemException(FileProblem.BAD_ARCHIVE) else usableName(it) }

    companion object {
        internal const val STAGING = ".file-manager-tmp"
        private const val SPACE_MARGIN = 16L * 1024 * 1024
        private const val BUFFER = 256 * 1024
        private const val MAX_NAME_BYTES = 255
        private const val FORBIDDEN = "/\\:*?\"<>|"

        private val OLD_ZIP_NAMES: Charset =
            runCatching { Charset.forName("IBM437") }.getOrDefault(Charsets.ISO_8859_1)

        private val ORDER = compareByDescending<AppFileEntry> { it.isDirectory }
            .thenComparator { a, b -> compareNatural(a.file.name, b.file.name) }

        fun pump(input: InputStream, output: OutputStream, name: String, work: FileWork) {
            val buffer = ByteArray(BUFFER)
            work.step(name)
            while (true) {
                val read = input.read(buffer)
                if (read < 0) break
                output.write(buffer, 0, read)
                work.step(name, read.toLong())
            }
        }

        /** [name] as a file can be called, or a [FileProblem.BAD_NAME]. */
        fun checkedName(name: String): String {
            val clean = name.trim()
            if (clean.isEmpty() || clean == "." || clean == ".." || clean == STAGING ||
                clean.any { it in FORBIDDEN || it.isISOControl() } || clean.toByteArray().size > MAX_NAME_BYTES
            ) throw FileProblemException(FileProblem.BAD_NAME)
            return clean
        }

        fun isName(name: String): Boolean = runCatching { checkedName(name) }.isSuccess

        /** A name from outside, made fit for a file. */
        fun usableName(name: String): String {
            var clean = name.map { if (it in FORBIDDEN || it.isISOControl()) '_' else it }.joinToString("").trim()
            while (clean.toByteArray().size > MAX_NAME_BYTES) clean = clean.drop(1)
            return if (clean.isEmpty() || clean == "." || clean == ".." || clean == STAGING) "_" else clean
        }

        /** [file] if its name is free, else with the first free number: "card (2).ps2". */
        fun freeName(file: File): File {
            if (!file.exists()) return file
            val dot = file.name.lastIndexOf('.').takeIf { it > 0 && !file.isDirectory } ?: file.name.length
            val stem = file.name.take(dot)
            val ending = file.name.drop(dot)
            return generateSequence(2) { it + 1 }.map { File(file.parentFile, "$stem ($it)$ending") }.first { !it.exists() }
        }

        /** Numbers by their value, so "slot 10" comes after "slot 9", and letters whatever their case. */
        internal fun compareNatural(a: String, b: String): Int {
            var i = 0
            var j = 0
            while (i < a.length && j < b.length) {
                if (a[i].isDigit() && b[j].isDigit()) {
                    val x = a.substring(i).takeWhile(Char::isDigit)
                    val y = b.substring(j).takeWhile(Char::isDigit)
                    val left = x.trimStart('0')
                    val right = y.trimStart('0')
                    val order = if (left.length != right.length) left.length - right.length else left.compareTo(right)
                    if (order != 0) return order
                    i += x.length
                    j += y.length
                } else {
                    val order = a[i].lowercaseChar().compareTo(b[j].lowercaseChar())
                    if (order != 0) return order
                    i++
                    j++
                }
            }
            val rest = (a.length - i) - (b.length - j)
            return if (rest != 0) rest else a.compareTo(b)
        }
    }
}
