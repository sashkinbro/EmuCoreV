// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

import android.content.Context
import android.content.SharedPreferences
import android.graphics.BitmapFactory
import android.net.ConnectivityManager
import android.net.Network
import android.net.Uri
import android.util.LruCache
import java.io.File
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.withContext

/** App-lifetime cover identity/cache service; never retains an Activity. */
class CoverArtRepository private constructor(context: Context) {
    private val app = context.applicationContext
    private val preferences = app.getSharedPreferences("emucorev_cover_ui", Context.MODE_PRIVATE)
    private val mutableStyle = MutableStateFlow(readStyle())
    val style: StateFlow<VitaCoverStyle> = mutableStyle.asStateFlow()
    private val mutableCacheVersion = MutableStateFlow(0L)
    val cacheVersion: StateFlow<Long> = mutableCacheVersion.asStateFlow()
    private val mutableRetryVersion = MutableStateFlow(0L)
    /** Bumped when connectivity returns so covers that failed while offline are retried (B102). */
    val retryVersion: StateFlow<Long> = mutableRetryVersion.asStateFlow()
    private data class Request(val titleId: String?, val igdbId: Long?, val candidatePath: String?,
                               val iconPath: String?, val style: VitaCoverStyle, val generation: Long)
    private val resolvedPaths = LruCache<Request, ResolvedVitaCover>(RESOLVED_PATH_CACHE_SIZE)

    private val preferenceListener = SharedPreferences.OnSharedPreferenceChangeListener { _, key ->
        if (key == STYLE_KEY) mutableStyle.value = readStyle()
    }

    private val cache = CoverDiskCache(File(app.cacheDir, "vita-managed-covers-v2"), CoverAssetFetcher { asset, target, limit ->
        // VitaCoverAsset validates every path and constructs the sole permitted remote host.
        download(asset.url, target, limit)
    }, ::validImageFile)

    private val catalogCovers = CatalogCoverCache(File(app.cacheDir, "catalog-covers")) { url, target ->
        try {
            download(url, target, CoverDiskCache.MAX_BYTES) == CoverFetchResult.DOWNLOADED && validImageFile(target)
        } catch (_: java.io.IOException) {
            false
        }
    }

    private val gameArtwork = GameCoverComposer(File(app.cacheDir, "vita-managed-covers-v2/game"))

    private val indexJson: String by lazy(LazyThreadSafetyMode.SYNCHRONIZED) {
        runCatching {
            app.assets.open("catalog/vita_covers.json").bufferedReader().use { reader ->
                val text = StringBuilder()
                val buffer = CharArray(8192)
                while (true) {
                    val count = reader.read(buffer)
                    if (count < 0) break
                    require(text.length + count <= 32 * 1024 * 1024)
                    text.append(buffer, 0, count)
                }
                text.toString()
            }
        }.getOrDefault("")
    }
    private val index: VitaCoverIndex by lazy(LazyThreadSafetyMode.SYNCHRONIZED) {
        VitaCoverIndex.fromJson(indexJson)
    }
    private val identities by lazy(LazyThreadSafetyMode.SYNCHRONIZED) {
        val fingerprint = MessageDigest.getInstance("SHA-256").digest(indexJson.toByteArray(Charsets.UTF_8))
            .joinToString("") { "%02x".format(it) }
        CoverAssetIdentityCache(fingerprint, preferences::getStringForIdentity) { key, value ->
            preferences.edit().putString(key, value).apply()
        }
    }

    init {
        preferences.registerOnSharedPreferenceChangeListener(preferenceListener)
        registerConnectivityRetry()
    }

    private fun registerConnectivityRetry() {
        val _ = runCatching {
            val manager = app.getSystemService(ConnectivityManager::class.java) ?: return
            val armed = java.util.concurrent.atomic.AtomicBoolean(manager.activeNetwork == null)
            manager.registerDefaultNetworkCallback(object : ConnectivityManager.NetworkCallback() {
                override fun onLost(network: Network) { armed.set(true) }
                override fun onAvailable(network: Network) {
                    if (!armed.compareAndSet(true, false)) return
                    cache.resetFailureBackoff()
                    mutableRetryVersion.update { it + 1 }
                }
            })
        }
    }

    fun setStyle(value: VitaCoverStyle) {
        mutableStyle.value = value
        preferences.edit().putString(STYLE_KEY, value.name).apply()
    }

    private fun readStyle(): VitaCoverStyle = runCatching {
        VitaCoverStyle.valueOf(preferences.getString(STYLE_KEY, VitaCoverStyle.THREE_D.name).orEmpty())
    }.getOrDefault(VitaCoverStyle.THREE_D)

    suspend fun resolveCover(
        titleId: String? = null,
        igdbId: Long? = null,
        candidatePath: String? = null,
        fallbackIconPath: String? = null,
        styleOverride: VitaCoverStyle? = null,
        cachedOnly: Boolean = false
    ): ResolvedVitaCover = withContext(Dispatchers.IO) {
        val request = Request(titleId, igdbId, candidatePath, fallbackIconPath,
            styleOverride ?: style.value, cacheVersion.value)
        val serialOnly = titleId != null && igdbId == null && candidatePath.isNullOrBlank()
        val known = if (serialOnly) identities.find(titleId, request.style) else null
        val resolver = VitaCoverResolver(index, cache, gameArtwork, ::usableLocalArtwork)
        val result = if (serialOnly && identities.isKnownMissing(titleId, request.style)) {
            // Negative identity cache: no index walk and no network, straight to the game's own art.
            resolver.gameFallback(titleId, fallbackIconPath, repositoryPending = false, cachedOnly = cachedOnly)
        } else if (known != null) {
            val file = if (cachedOnly) cache.findCached(known) else cache.resolve(known)
            if (file == null) resolver.gameFallback(titleId, fallbackIconPath, repositoryPending = true, cachedOnly = cachedOnly)
            else ResolvedVitaCover(file.absolutePath, request.style == VitaCoverStyle.THREE_D, known.igdbId, known.url)
        } else {
            val resolved = resolver
                .resolve(titleId, igdbId, candidatePath, fallbackIconPath, request.style, cachedOnly)
            if (serialOnly) {
                val asset = index.find(titleId, style = request.style)
                if (asset != null) identities.remember(titleId, asset)
                else identities.rememberMissing(titleId, request.style)
            }
            resolved
        }
        if (result.path != null && request.generation == cacheVersion.value) resolvedPaths.put(request, result)
        result
    }

    /** Memory-only identity lookup; safe during composition, without disk or network work. */
    fun peekResolvedCover(titleId: String?, igdbId: Long?, candidatePath: String?,
                          fallbackIconPath: String?, style: VitaCoverStyle): ResolvedVitaCover? =
        resolvedPaths.get(Request(titleId, igdbId, candidatePath, fallbackIconPath, style, cacheVersion.value))

    /** Where the cover of a game of the catalogue is kept, without looking whether it is there. */
    fun catalogCoverPath(link: String?): String? = catalogCovers.fileOf(link)?.absolutePath

    /** The same cover, downloaded from IGDB the first time. */
    suspend fun loadCatalogCover(link: String?): String? = catalogCovers.load(link)?.absolutePath

    /** Stable shareable URL without fetching; local custom artwork is never uploaded. */
    suspend fun buildPublicCoverUrl(
        titleId: String? = null,
        igdbId: Long? = null,
        candidatePath: String? = null,
        styleOverride: VitaCoverStyle? = null
    ): String? = withContext(Dispatchers.IO) {
        if (candidatePath != null && !VitaCoverIndex.isManagedRemoteUrl(candidatePath) &&
            !cache.isManagedPath(VitaCoverResolver.localFile(candidatePath)?.path ?: candidatePath) &&
            usableLocalArtwork(candidatePath)) return@withContext null
        index.find(titleId, igdbId, candidatePath, styleOverride ?: style.value)?.url
    }

    suspend fun clearManagedCache(): CoverCacheClearResult = try {
        cache.clear()
    } finally {
        catalogCovers.clear()
        // Also notify after a cancelled/partially completed clear so existing cards
        // cannot retain a disk-backed bitmap whose file may already be gone.
        resolvedPaths.evictAll()
        mutableCacheVersion.update { it + 1 }
    }

    private fun usableLocalArtwork(path: String): Boolean = runCatching {
        val file = VitaCoverResolver.localFile(path)
        if (file != null) return@runCatching validImageFile(file)
        if (!path.startsWith("content://")) return@runCatching false
        val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        app.contentResolver.openInputStream(Uri.parse(path))?.let { BoundedCoverInputStream(it) }?.use { input ->
            BitmapFactory.decodeStream(input, null, bounds)
            Unit
        } ?: return@runCatching false
        validBounds(bounds)
    }.getOrDefault(false)

    private suspend fun download(url: String, target: File, maxBytes: Long): CoverFetchResult {
        var connection = openCoverConnection(url)
        try {
            var redirects = 0
            var status = connection.responseCode
            // Follow only same-host https redirects, manually and bounded (B102).
            while (status in REDIRECT_STATUSES) {
                val next = followableRedirect(connection.url.toString(), connection.getHeaderField("Location"))
                if (next == null || ++redirects > MAX_REDIRECTS) return CoverFetchResult.RETRYABLE_FAILURE
                connection.disconnect()
                connection = openCoverConnection(next)
                status = connection.responseCode
            }
            if (status == 404 || status == 410) return CoverFetchResult.NOT_FOUND
            if (status != 200) return CoverFetchResult.RETRYABLE_FAILURE
            val length = connection.contentLengthLong
            if (length == 0L || length > maxBytes) return CoverFetchResult.RETRYABLE_FAILURE
            connection.inputStream.use { input ->
                target.outputStream().use { output ->
                    val buffer = ByteArray(16 * 1024)
                    var bytes = 0L
                    while (true) {
                        currentCoroutineContext().ensureActive()
                        val count = input.read(buffer)
                        if (count < 0) break
                        bytes += count
                        if (bytes > maxBytes) return CoverFetchResult.RETRYABLE_FAILURE
                        output.write(buffer, 0, count)
                    }
                    output.fd.sync()
                }
            }
            return CoverFetchResult.DOWNLOADED
        } finally {
            connection.disconnect()
        }
    }

    private fun openCoverConnection(url: String): HttpURLConnection =
        (URL(url).openConnection() as HttpURLConnection).apply {
            connectTimeout = 10_000
            readTimeout = 15_000
            instanceFollowRedirects = false
            setRequestProperty("User-Agent", "EmuCoreV-Covers/2")
        }

    companion object {
        private const val STYLE_KEY = "cover_style"
        /** Sized for libraries of several hundred titles (B103); entries are small path records. */
        internal const val RESOLVED_PATH_CACHE_SIZE = 1024
        private const val MAX_REDIRECTS = 3
        private val REDIRECT_STATUSES = setOf(301, 302, 303, 307, 308)

        /** Absolute https target of a redirect on the same host and default port, else null. */
        internal fun followableRedirect(from: String, location: String?): String? = runCatching {
            if (location.isNullOrBlank()) return null
            val base = java.net.URI(from)
            val target = base.resolve(location.trim())
            target.toString().takeIf {
                base.scheme == "https" && target.scheme == "https" && target.userInfo == null &&
                    target.port == -1 && target.host.equals(base.host, ignoreCase = true)
            }
        }.getOrNull()
        @Volatile private var instance: CoverArtRepository? = null

        fun get(context: Context): CoverArtRepository = instance ?: synchronized(this) {
            instance ?: CoverArtRepository(context.applicationContext).also { instance = it }
        }

        private fun validImageFile(file: File): Boolean {
            if (!file.isFile || file.length() !in 1..CoverDiskCache.MAX_BYTES) return false
            val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            BitmapFactory.decodeFile(file.absolutePath, bounds)
            return validBounds(bounds)
        }

        private fun validBounds(bounds: BitmapFactory.Options): Boolean =
            CoverImagePolicy.validBounds(bounds.outWidth, bounds.outHeight) &&
                bounds.outMimeType?.startsWith("image/") == true
    }
}

private fun SharedPreferences.getStringForIdentity(key: String): String? = getString(key, null)
