// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

import java.io.File
import java.net.URI

data class ResolvedVitaCover(
    val path: String?,
    val is3d: Boolean = false,
    val igdbId: Long? = null,
    val publicUrl: String? = null,
    /** Built from the game's own sce_sys images, never a managed repository asset. */
    val fromGame: Boolean = false,
    /** A repository cover exists but is not on disk yet; a later load may replace this art. */
    val upgradable: Boolean = false
)

/** A portrait cover composed from the installed game's own icon0/pic0; null when unusable. */
fun interface GameArtworkSource {
    suspend fun compose(titleId: String, iconPath: String): File?
}

/**
 * Order: custom art, repository cover (exact reviewed serial; every regional serial of a game
 * maps to the same IGDB entry in the index), the game's own images, then the title placeholder.
 */
internal class VitaCoverResolver(
    private val index: VitaCoverIndex,
    private val cache: CoverDiskCache,
    private val gameArtwork: GameArtworkSource? = null,
    private val usableLocal: (String) -> Boolean
) {
    suspend fun resolve(titleId: String?, igdbId: Long?, candidatePath: String?, fallbackIconPath: String?,
                        style: VitaCoverStyle, cachedOnly: Boolean = false): ResolvedVitaCover {
        val custom = candidatePath?.takeIf { it.isNotBlank() && isLocal(it) &&
            !cache.isManagedPath(localFile(it)?.path ?: it) && !sameLocal(it, fallbackIconPath) && usableLocal(it) }
        if (custom != null) return ResolvedVitaCover(custom)
        val asset = index.find(titleId, igdbId, candidatePath, style)
        if (asset != null) {
            (if (cachedOnly) cache.findCached(asset) else cache.resolve(asset))?.let { file ->
                return ResolvedVitaCover(file.absolutePath, style == VitaCoverStyle.THREE_D, asset.igdbId, asset.url)
            }
        }
        return gameFallback(titleId, fallbackIconPath, repositoryPending = asset != null, cachedOnly = cachedOnly)
    }

    /**
     * The game's own artwork when the repository has no usable cover. A cache-only probe for a
     * title the repository does have leaves the slot to the managed load (no fallback flash).
     */
    suspend fun gameFallback(titleId: String?, iconPath: String?, repositoryPending: Boolean,
                             cachedOnly: Boolean): ResolvedVitaCover {
        if (repositoryPending && cachedOnly) return ResolvedVitaCover(null)
        val serial = titleId?.let(VitaCoverIndex::normalizeTitleId) ?: return ResolvedVitaCover(null)
        val icon = iconPath?.takeIf { localFile(it) != null } ?: return ResolvedVitaCover(null)
        val file = gameArtwork?.compose(serial, icon) ?: return ResolvedVitaCover(null)
        return ResolvedVitaCover(file.absolutePath, fromGame = true, upgradable = repositoryPending)
    }

    companion object {
        fun localFile(path: String): File? = runCatching {
            when {
                path.startsWith("file:") -> File(URI(path))
                path.contains("://") -> null
                else -> File(path)
            }
        }.getOrNull()

        private fun isLocal(path: String): Boolean = path.startsWith("content://") || localFile(path) != null

        private fun sameLocal(first: String, second: String?): Boolean {
            if (second == null) return false
            if (first == second) return true
            val firstFile = localFile(first) ?: return false
            val secondFile = localFile(second) ?: return false
            return runCatching { firstFile.canonicalFile == secondFile.canonicalFile }.getOrDefault(false)
        }
    }
}
