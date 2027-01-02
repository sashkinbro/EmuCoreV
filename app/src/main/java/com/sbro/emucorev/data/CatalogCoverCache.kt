// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

import java.io.File
import java.util.concurrent.ConcurrentHashMap
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.sync.withPermit
import kotlinx.coroutines.withContext

/**
 * The covers of the catalogue, by the links to IGDB its database has; kept on the disk, so each is downloaded once.
 * The covers of our own repository are for the library. [fetch] puts a link's picture into a file, or says no.
 */
class CatalogCoverCache(private val directory: File, private val fetch: suspend (url: String, target: File) -> Boolean) {
    private val loading = ConcurrentHashMap<String, Mutex>()
    private val downloads = Semaphore(6)

    /** Where the picture of [link] is or will be; null if the link is not one to a cover at IGDB. */
    fun fileOf(link: String?): File? = imageOf(link)?.let { File(directory, "$it.jpg") }

    /** The picture on the disk, downloaded if it is not there yet; null if it could not be had. */
    suspend fun load(link: String?): File? = withContext(Dispatchers.IO) {
        val image = imageOf(link) ?: return@withContext null
        val file = File(directory, "$image.jpg")
        loading.computeIfAbsent(image) { Mutex() }.withLock {
            if (file.isFile) return@withLock file
            downloads.withPermit {
                directory.mkdirs()
                val part = File(directory, "$image.part")
                try {
                    file.takeIf { fetch(urlOf(image), part) && part.renameTo(file) }
                } finally {
                    part.delete()
                }
            }
        }
    }

    fun clear() {
        directory.listFiles()?.forEach { it.delete() }
    }

    companion object {
        private val LINK = Regex("(?:https:)?//images\\.igdb\\.com/igdb/image/upload/t_[A-Za-z0-9_]+/([A-Za-z0-9_-]{1,128})\\.(?:jpg|png|webp)")

        private fun imageOf(link: String?): String? = link?.let { LINK.matchEntire(it)?.groupValues?.get(1) }

        /** The database has the small size; on a tablet a card is wider than that. */
        internal fun urlOf(image: String) = "https://images.igdb.com/igdb/image/upload/t_cover_big_2x/$image.jpg"
    }
}
