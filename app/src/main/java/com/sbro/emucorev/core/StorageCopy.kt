// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import java.io.File
import java.io.IOException

/**
 * Copying the Vita file system from the storage in use to another one.
 *
 * What the user has made (saves, trophies, data of homebrew and PSP games) goes by age: the newer one is in the target
 * afterwards, and a copy that had to give way is kept in the folder `replaced`. A save and the trophies of a game are
 * taken as a whole, files of two playthroughs are never mixed.
 */
internal class StorageCopy(
    private val replaced: File? = null,
    private val onFile: (copied: Int, skipped: Int, current: File) -> Unit = { _, _, _ -> }
) {
    /** [path] is the place of [source] in the Vita file system, "" for its root. */
    fun copy(source: File, target: File, path: String = "") {
        if (!source.isDirectory) {
            copyFile(source, target, path)
        } else if (path.matches(WHOLE) && target.list().orEmpty().isNotEmpty()) {
            copyWhole(source, target, path)
        } else {
            target.mkdirs()
            children(source).forEach { child -> copy(child, File(target, child.name), if (path.isEmpty()) child.name else "$path/${child.name}") }
        }
    }

    private fun copyFile(source: File, target: File, path: String) {
        val userData = path.matches(USER_DATA)
        if (!isNeeded(source, target, userData)) {
            onFile(0, 1, source)
            return
        }
        target.parentFile?.mkdirs()
        if (userData && target.isFile) keep(target, path)
        writeFile(source, target)
        onFile(1, 0, source)
    }

    private fun copyWhole(source: File, target: File, path: String) {
        val from = files(source)
        val to = files(target)
        val same = from.keys == to.keys && from.all { (name, file) -> file.length() == to.getValue(name).length() && !isNewer(file, to.getValue(name)) }
        val targetIsNewer = (to.values.maxOfOrNull(File::lastModified) ?: 0L) - (from.values.maxOfOrNull(File::lastModified) ?: 0L) > TIME_STEP_MS
        if (same || targetIsNewer) {
            from.values.forEach { onFile(0, 1, it) }
            return
        }
        // beside everything else first: the old folder leaves its place only when the new one is complete
        val prepared = File(replaced ?: target.parentFile!!, "${target.name}$PART")
        try {
            prepared.deleteRecursively()
            from.forEach { (name, file) ->
                val copy = File(prepared, name)
                copy.parentFile!!.mkdirs()
                writeFile(file, copy)
                onFile(1, 0, file)
            }
            keep(target, path)
            if (!prepared.renameTo(target)) throw IOException("Cannot put ${target.name} in its place")
        } finally {
            prepared.deleteRecursively()
        }
    }

    /** Takes [target] out of the way, into the folder of the replaced ones. */
    private fun keep(target: File, path: String) {
        val folder = replaced ?: return check(target.deleteRecursively()) { "Cannot replace ${target.name}" }
        val place = generateSequence(0) { it + 1 }.map { File(folder, if (it == 0) path else "$path.$it") }.first { !it.exists() }
        place.parentFile!!.mkdirs()
        if (!target.renameTo(place)) throw IOException("Cannot keep the replaced ${target.name}")
    }

    companion object {
        private const val PART = ".moving-part"

        /** storages keep times in steps of up to two seconds */
        private const val TIME_STEP_MS = 2_000L
        private val USER_DATA = Regex("ux0/(user|data|pspemu)(/.*)?")
        private val WHOLE = Regex("ux0/user/[^/]+/(savedata|trophy/data)/[^/]+")

        private fun isNewer(a: File, b: File) = a.lastModified() - b.lastModified() > TIME_STEP_MS

        private fun children(folder: File) =
            folder.listFiles().orEmpty().filterNot { (InstallLeftovers.isLeftover(it.name) && !InstallLeftovers.isUnfinishedMerge(it.name)) || it.name.endsWith(PART) }

        private fun files(folder: File): Map<String, File> =
            folder.walkTopDown().filter { it.isFile && !it.name.endsWith(PART) }.associateBy { it.relativeTo(folder).invariantSeparatorsPath }

        /** A file that is missing in the target, has another size or is older there; the user's data only when it is not the newer one. */
        internal fun isNeeded(source: File, target: File, userData: Boolean): Boolean =
            !target.isFile || isNewer(source, target) || (source.length() != target.length() && !(userData && isNewer(target, source)))

        /** The target gets the file whole or not at all, with the time of the original. */
        internal fun writeFile(source: File, target: File) {
            val part = File(target.parentFile, target.name + PART)
            try {
                source.inputStream().use { input ->
                    part.outputStream().use { output ->
                        input.copyTo(output, 1 shl 20)
                        output.fd.sync()
                    }
                }
                val _ = part.setLastModified(source.lastModified())
                if (!part.renameTo(target)) {
                    target.delete()
                    if (!part.renameTo(target)) throw IOException("Cannot put ${target.name} in its place")
                }
            } finally {
                part.delete()
            }
        }
    }
}
