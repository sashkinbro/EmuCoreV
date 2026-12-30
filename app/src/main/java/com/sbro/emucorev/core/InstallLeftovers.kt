// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import android.content.Context
import android.util.Log
import com.sbro.emucorev.core.downloads.GuestDownloads
import com.sbro.emucorev.core.downloads.GuestTransferPhase
import com.sbro.emucorev.core.downloads.GuestTransferStore
import java.io.File

/**
 * What an install that was killed leaves beside the installed titles. The core (packages/staged_install.h) prepares
 * content whole in "<name>.install-…", ".patch-…", ".promote-…" or ".pkg-…" and moves the old folder to
 * "<name>.backup-…" for the moment of the exchange. A backup without its folder is the only copy of the title: it goes
 * back. Everything else is rubbish of gigabytes and is deleted. None of them is ever a title of the library.
 */
object InstallLeftovers {
    private const val TAG = "InstallLeftovers"
    private const val MIN_AGE_MS = 30 * 60 * 1000L
    private val name = Regex("""^(.+)\.(pkg|install|patch|promote|backup|merge)-[0-9a-fA-F-]+(_dec)?$""")

    fun isLeftover(directoryName: String): Boolean = name.matches(directoryName)

    /** The folder the leftover belongs to: "PCSE00001" of "PCSE00001.patch-1a2b-…". */
    fun ownerOf(directoryName: String): String? = name.matchEntire(directoryName)?.groupValues?.get(1)

    private fun isBackup(directoryName: String): Boolean = name.matchEntire(directoryName)?.groupValues?.get(2) == "backup"

    /** A whole patch on its way into the game: the core finishes it at its next start (staged_install.h). Never rubbish while the game is there. */
    fun isUnfinishedMerge(directoryName: String): Boolean = name.matchEntire(directoryName)?.groupValues?.get(2) == "merge"

    /** Nothing happens while an install runs. Returns how many folders were put back or deleted. */
    fun sweep(context: Context): Int {
        if (EmulatorStorage.isStorageUnavailable(context) || EmulatorStorage.isInstallRunning(context)) return 0
        val registry = GuestDownloads.registryFile(context)
        if (GuestTransferStore(registry).read().any { it.phase == GuestTransferPhase.INSTALLING.name }) return 0
        return sweep(File(EmulatorStorage.storageRoot(context), "vita/ux0"), System.currentTimeMillis())
    }

    internal fun sweep(ux0: File, nowMs: Long): Int {
        var handled = 0
        parents(ux0).forEach { parent ->
            val leftovers = directories(parent).filter { isLeftover(it.name) }
            leftovers.filter { isBackup(it.name) }.groupBy { ownerOf(it.name)!! }.forEach { (owner, backups) ->
                val target = File(parent, owner)
                if (!target.exists() && backups.maxBy(File::lastModified).renameTo(target)) {
                    handled++
                    log("put $owner back from its backup")
                }
            }
            leftovers.forEach { directory ->
                // a backup is only rubbish once the folder it was made of is there
                val ownerIsThere = File(parent, ownerOf(directory.name)!!).exists()
                val needed = if (isUnfinishedMerge(directory.name)) ownerIsThere else isBackup(directory.name) && !ownerIsThere
                if (!needed && directory.exists() && nowMs - directory.lastModified() >= MIN_AGE_MS && directory.deleteRecursively()) {
                    handled++
                    log("removed ${directory.name}")
                }
            }
        }
        return handled
    }

    private fun parents(ux0: File): List<File> =
        listOf("app", "patch", "theme", "addcont").map { File(ux0, it) } +
            directories(File(ux0, "addcont")).filterNot { isLeftover(it.name) }

    private fun directories(parent: File): List<File> = parent.listFiles(File::isDirectory).orEmpty().toList()

    private fun log(text: String) {
        val _ = runCatching { Log.i(TAG, text) }
    }
}
