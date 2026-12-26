// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.tv

import android.content.Context
import android.net.ConnectivityManager
import android.os.Build
import android.os.Environment
import android.os.storage.StorageManager
import java.io.File
import java.net.InetAddress

/** What is being chosen, so the browser can start in the right folder and tell the right files apart. */
enum class TvFilePurpose(val folder: String) {
    FIRMWARE("firmware"),
    GAMES("games"),
    OTHER("files")
}

/** A place the browser can open. [root] is as far up as it goes. */
data class TvFileSource(
    val root: File,
    /** The drive's name; null for the TV's own storage. */
    val drive: String?,
    /** The app's own folder there: always open to it, on every Android version. */
    val own: Boolean
)

/**
 * Where files can be on a TV. Without a system picker the app sees only its own folder on each drive: it asks
 * for no storage permission.
 */
object TvFileSources {
    const val FOLDER = "tv"

    private fun opensWholeDrives(): Boolean =
        Build.VERSION.SDK_INT >= Build.VERSION_CODES.R && Environment.isExternalStorageManager()

    /** Reads the drives, so not for the main thread. */
    fun find(context: Context): List<TvFileSource> {
        val manager = context.getSystemService(StorageManager::class.java)
        val own = context.getExternalFilesDirs(null).filterNotNull().mapIndexed { index, files ->
            val volume = manager?.getStorageVolume(files)
            val drive = if (index == 0) null else volume?.getDescription(context) ?: files.path.split('/').getOrNull(2)
            TvFileSource(File(files, FOLDER), drive, own = true)
        }
        val whole = if (!opensWholeDrives()) emptyList() else own.mapNotNull { source ->
            val root = File(source.root.path.substringBefore("/Android/data/"))
            source.copy(root = root, own = false).takeIf { !root.listFiles().isNullOrEmpty() }
        }
        own.forEach { source ->
            TvFilePurpose.entries.forEach { runCatching { File(source.root, it.folder).mkdirs() } }
        }
        return whole.sortedBy { it.drive == null } + own.filter { it.root.isDirectory }
    }

    /** The TV's address in the home network (cable or Wi-Fi), null when it has none. */
    fun localAddress(context: Context): InetAddress? {
        val connectivity = context.getSystemService(ConnectivityManager::class.java) ?: return null
        val active = connectivity.activeNetwork?.let(connectivity::getLinkProperties)?.linkAddresses.orEmpty().map { it.address }
        return TvTransferServer.localAddress(active.asSequence())
    }
}
