// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

import java.net.URI
import java.util.Locale
import org.json.JSONObject

enum class VitaCoverStyle { FLAT, THREE_D }

data class VitaCoverAsset(
    /** Null for an application without an entry there, whose cover was drawn for us: it goes by its title id. */
    val igdbId: Long?,
    val style: VitaCoverStyle,
    val revision: String,
    val relativePath: String,
    val sha256: String
) {
    init {
        require((igdbId == null || igdbId > 0) && revision.matches(Regex("[a-f0-9]{40}")))
        require(sha256.matches(Regex("[a-f0-9]{64}")))
        require(if (igdbId != null) name == igdbId.toString() else VitaCoverIndex.normalizeTitleId(name) == name)
        require(relativePath == pathOf(name, style))
    }
    val name: String get() = relativePath.substringAfterLast('/').removeSuffix(".webp")
    val url: String get() = "https://raw.githubusercontent.com/sashkinbro/EmuCoreV-Covers/$revision/$relativePath"
    val cacheKey: String get() = "$revision/${style.name}/$name-$sha256.webp"

    companion object {
        fun pathOf(name: String, style: VitaCoverStyle) =
            "covers/${if (style == VitaCoverStyle.THREE_D) "3d/" else ""}$name.webp"
    }
}

/** Immutable, reviewed identity snapshot. No name matching or IGDB API access. */
class VitaCoverIndex private constructor(
    private val games: Map<Long, Game> = emptyMap(),
    private val serials: Map<String, Long> = emptyMap(),
    private val imageIds: Map<String, List<Long>> = emptyMap(),
    private val own: Map<String, Game> = emptyMap()
) {
    private data class Game(val flat: VitaCoverAsset, val threeD: VitaCoverAsset, val imageId: String = "") {
        fun of(style: VitaCoverStyle) = if (style == VitaCoverStyle.THREE_D) threeD else flat
    }
    private val serialsByIgdbId = serials.entries.groupBy({ it.value }, { it.key })
        .mapValues { (_, values) -> values.sorted() }

    /** Only reviewed serial mappings for this exact known IGDB ID; no regional/name derivation. */
    fun serialsForIgdbId(igdbId: Long): List<String> =
        if (igdbId <= 0 || igdbId !in games) emptyList() else serialsByIgdbId[igdbId].orEmpty()

    /** Exact reviewed serial -> IGDB id (B100); null for unknown or conflicting serials. */
    fun igdbIdForSerial(titleId: String?): Long? {
        val serial = titleId?.let(::normalizeTitleId) ?: return null
        return serials[serial]
    }

    fun find(titleId: String? = null, igdbId: Long? = null, candidateUrl: String? = null,
             style: VitaCoverStyle = VitaCoverStyle.THREE_D): VitaCoverAsset? {
        findOwn(titleId, igdbId, candidateUrl)?.let { return it.of(style) }
        val serialId = if (titleId != null) {
            val serial = normalizeTitleId(titleId) ?: return null
            serials[serial] ?: return null
        } else null
        if (igdbId != null && (igdbId <= 0 || igdbId !in games)) return null
        val candidateId = if (!candidateUrl.isNullOrBlank()) {
            val image = sourceImageId(candidateUrl)
            when {
                image != null -> imageIds[image]?.singleOrNull() ?: return null
                isManagedRemoteUrl(candidateUrl) -> repoGameId(candidateUrl)?.takeIf { it in games } ?: return null
                else -> null
            }
        } else null
        val identities = listOfNotNull(serialId, igdbId, candidateId).distinct()
        val id = identities.singleOrNull() ?: return null
        return games[id]?.of(style)
    }

    private fun findOwn(titleId: String?, igdbId: Long?, candidateUrl: String?): Game? {
        if (own.isEmpty() || igdbId != null) return null
        val managed = candidateUrl?.takeIf { it.isNotBlank() && isManagedRemoteUrl(it) }
        val named = managed?.let { repoName(it) ?: return null }
        val serial = if (titleId != null) normalizeTitleId(titleId) else named
        return serial?.takeIf { named == null || named == it }?.let(own::get)
    }

    companion object {
        private const val REPO_PATH = "/sashkinbro/EmuCoreV-Covers/"

        fun normalizeTitleId(value: String): String? = value.uppercase(Locale.ROOT)
            .replace(Regex("[-_.\\s]"), "").takeIf { it.matches(Regex("[A-Z]{4}[0-9]{5}")) }

        /** Only a known source host or our repository is classified as managed remote art. */
        fun isManagedRemoteUrl(value: String): Boolean {
            val uri = uri(value) ?: return false
            return uri.host.equals("images.igdb.com", true) ||
                (uri.host.equals("raw.githubusercontent.com", true) && uri.path.startsWith(REPO_PATH))
        }

        private fun uri(value: String): URI? = runCatching {
            URI(if (value.startsWith("//")) "https:$value" else value)
                .takeIf { it.scheme == "https" && it.userInfo == null && it.port == -1 &&
                    it.rawQuery == null && it.rawFragment == null && it.rawPath == it.path }
        }.getOrNull()

        private fun sourceImageId(value: String): String? {
            val uri = uri(value) ?: return null
            if (!uri.host.equals("images.igdb.com", true)) return null
            return Regex("/igdb/image/upload/t_[A-Za-z0-9_]+/([A-Za-z0-9_-]{1,128})\\.(?:jpg|png|webp)")
                .matchEntire(uri.path)?.groupValues?.get(1)
        }

        private fun repoGameId(value: String): Long? = repoName(value)?.toLongOrNull()

        private fun repoName(value: String): String? {
            val uri = uri(value) ?: return null
            if (!uri.host.equals("raw.githubusercontent.com", true)) return null
            return Regex("${REPO_PATH}[a-f0-9]{40}/covers/(?:3d/)?([1-9][0-9]*|[A-Z]{4}[0-9]{5})\\.webp")
                .matchEntire(uri.path)?.groupValues?.get(1)
        }

        private fun assets(json: JSONObject, id: Long?, revision: String): Pair<VitaCoverAsset, VitaCoverAsset> =
            VitaCoverAsset(id, VitaCoverStyle.FLAT, revision, json.getString("path"), json.getString("sha256").lowercase(Locale.ROOT)) to
                VitaCoverAsset(id, VitaCoverStyle.THREE_D, revision, json.getString("path_3d"), json.getString("sha256_3d").lowercase(Locale.ROOT))

        /** Malformed snapshots fail closed; malformed records cannot authorize a download. */
        fun fromJson(json: String): VitaCoverIndex = runCatching {
            require(json.length <= 32 * 1024 * 1024)
            val root = JSONObject(json)
            require(root.opt("schema_version") is Number && root.optInt("schema_version") == 2)
            val revision = root.getString("asset_revision").lowercase(Locale.ROOT)
            require(revision.matches(Regex("[a-f0-9]{40}")))
            val gameJson = root.getJSONObject("games")
            val serialJson = root.getJSONObject("serials")
            require(gameJson.length() <= 20_000 && serialJson.length() <= 200_000)
            val games = mutableMapOf<Long, Game>()
            gameJson.keys().forEach { key ->
                val id = key.toLongOrNull()?.takeIf { it > 0 && it.toString() == key } ?: return@forEach
                val game = gameJson.optJSONObject(key) ?: return@forEach
                runCatching {
                    val image = game.getString("source_image_id")
                    require(image.matches(Regex("[A-Za-z0-9_-]{1,128}")))
                    require(sourceImageId(game.getString("source_url")) == image)
                    val (flat, threeD) = assets(game, id, revision)
                    Game(flat, threeD, image)
                }.getOrNull()?.let { games[id] = it }
            }
            val serials = mutableMapOf<String, Long>()
            val conflicts = mutableSetOf<String>()
            serialJson.keys().forEach { key ->
                val serial = normalizeTitleId(key) ?: return@forEach
                val value = serialJson.opt(key) as? String
                val id = value?.toLongOrNull()?.takeIf { it > 0 && it.toString() == value && it in games }
                if (id == null || serials[serial]?.let { it != id } == true) conflicts += serial
                else serials[serial] = id
            }
            conflicts.forEach(serials::remove)
            // each with the revision it came with: a new one for all would load every cover of the library again
            val own = mutableMapOf<String, Game>()
            root.optJSONObject("own")?.let { ownJson ->
                ownJson.keys().forEach { key ->
                    val cover = ownJson.optJSONObject(key)?.takeIf { normalizeTitleId(key) == key && key !in serials } ?: return@forEach
                    runCatching {
                        val (flat, threeD) = assets(cover, null, cover.getString("revision").lowercase(Locale.ROOT))
                        require(flat.name == key && threeD.name == key)
                        Game(flat, threeD)
                    }.getOrNull()?.let { own[key] = it }
                }
            }
            VitaCoverIndex(games.toMap(), serials.toMap(), games.entries.groupBy({ it.value.imageId }, { it.key }), own.toMap())
        }.getOrElse { VitaCoverIndex() }
    }
}
