// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

import java.io.File
import java.io.IOException

/**
 * Puts imported saves in the place of those that are there. The new ones are copied whole beside the save folder first
 * and exchanged by renames; the old ones are deleted only when everything is in its place. A full storage or the end of
 * the process leaves the old save or the new one, never a part of either.
 */
internal object SaveDirectoryExchange {
    private const val WORK = ".savedata-import"

    private fun work(saveRoot: File) = File(saveRoot.absoluteFile.parentFile, WORK)

    @Synchronized
    fun replace(saveRoot: File, sources: Map<String, File>, copy: (File, File) -> Unit = { from, to -> val _ = from.copyRecursively(to, overwrite = true) }) {
        saveRoot.mkdirs()
        recover(saveRoot)
        val work = work(saveRoot)
        if (!work.deleteRecursively()) throw IOException("Cannot clear ${work.name}")
        val fresh = File(work, "new").apply { mkdirs() }
        val old = File(work, "old").apply { mkdirs() }
        try {
            sources.forEach { (saveId, source) ->
                val whole = File(fresh, saveId).apply { mkdirs() }
                copy(source, whole)
            }
        } catch (error: Throwable) {
            work.deleteRecursively()
            throw error
        }
        val placed = mutableListOf<String>()
        try {
            sources.keys.forEach { saveId ->
                val target = File(saveRoot, saveId)
                if (target.exists()) move(target, File(old, saveId))
                move(File(fresh, saveId), target)
                placed += saveId
            }
        } catch (error: Throwable) {
            placed.forEach { File(saveRoot, it).deleteRecursively() }
            recover(saveRoot)
            throw error
        }
        work.deleteRecursively()
    }

    /** A process that ended between the two renames: the old save is waiting in the work folder. */
    @Synchronized
    fun recover(saveRoot: File) {
        File(work(saveRoot), "old").listFiles().orEmpty().forEach { saved ->
            val target = File(saveRoot, saved.name)
            if (!target.exists()) {
                saveRoot.mkdirs()
                val _ = saved.renameTo(target)
            }
        }
    }

    private fun move(from: File, to: File) {
        if (!from.renameTo(to)) throw IOException("Cannot move ${from.name}")
    }
}
