// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data.store

import android.content.Context
import com.sbro.emucorev.data.theme.ThemePackageRepository
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.withContext
import kotlinx.serialization.Serializable
import kotlinx.serialization.json.Json
import java.io.File

data class InstalledStoreItem(
    val id: String,
    val kind: StoreKind,
    val version: Int,
    val directory: File
)

/**
 * What is installed from the Store, discovered from disk: wallpapers, sounds and controls under
 * `filesDir/store/<kind>/<id>/`, themes through [ThemePackageRepository]. Ids are unique across kinds.
 */
class StoreInstalls private constructor(context: Context) {
    private val appContext = context.applicationContext
    private val themes = ThemePackageRepository.getInstance(appContext)
    private val _installed = MutableStateFlow<Map<String, InstalledStoreItem>>(emptyMap())

    /** Installed items by id. Call [refresh] after changing files outside this class. */
    val installed: StateFlow<Map<String, InstalledStoreItem>> = _installed.asStateFlow()

    init {
        refresh()
    }

    fun find(id: String?): InstalledStoreItem? = id?.let { _installed.value[it] }

    @Synchronized
    fun refresh() {
        val found = LinkedHashMap<String, InstalledStoreItem>()
        themes.reload()
        themes.installed.value.forEach { pack ->
            found[pack.id] = InstalledStoreItem(pack.id, StoreKind.THEME, pack.spec.version, pack.directory)
        }
        scan(StoreKind.WALLPAPER, WALLPAPER_JSON, found)
        scan(StoreKind.SOUNDS, SOUNDS_JSON, found)
        scan(StoreKind.CONTROLS, CONTROLS_JSON, found)
        scan(StoreKind.FONT, FONT_JSON, found)
        scan(StoreKind.HANDLE, HANDLE_JSON, found)
        scan(StoreKind.MOTION, MOTION_JSON, found)
        _installed.value = found
    }

    /** Deletes the installed files of [id]. Clearing applied preferences is [StoreApplier.remove]'s job. */
    suspend fun remove(id: String): Boolean = withContext(Dispatchers.IO) {
        val item = find(id) ?: return@withContext false
        val removed = if (item.kind == StoreKind.THEME) themes.remove(id) else item.directory.deleteRecursively()
        refresh()
        removed
    }

    private fun scan(kind: StoreKind, manifestName: String, into: MutableMap<String, InstalledStoreItem>) {
        kindDirectory(appContext, kind).listFiles().orEmpty()
            .filter { it.isDirectory && !it.name.startsWith(".") }
            .forEach { directory ->
                val header = runCatching {
                    JSON.decodeFromString<Header>(File(directory, manifestName).readText())
                }.getOrNull() ?: return@forEach
                if (header.id != directory.name) return@forEach
                into[header.id] = InstalledStoreItem(header.id, kind, header.version, directory)
            }
    }

    @Serializable
    private data class Header(val id: String = "", val version: Int = 0)

    companion object {
        internal const val WALLPAPER_JSON = "wallpaper.json"
        internal const val SOUNDS_JSON = "sounds.json"
        internal const val CONTROLS_JSON = "controls.json"
        internal const val FONT_JSON = "font.json"
        internal const val HANDLE_JSON = "handle.json"
        internal const val MOTION_JSON = "motion.json"
        internal val ID_PATTERN = Regex("[a-z0-9-]{3,48}")
        internal val JSON = Json {
            ignoreUnknownKeys = true
            explicitNulls = false
        }

        /** `filesDir/store/<wallpapers|sounds|controls|fonts|handles|motions>`; themes live in ThemePackageRepository's directory. */
        internal fun kindDirectory(context: Context, kind: StoreKind): File {
            val name = when (kind) {
                StoreKind.WALLPAPER -> "wallpapers"
                StoreKind.SOUNDS -> "sounds"
                StoreKind.CONTROLS -> "controls"
                StoreKind.FONT -> "fonts"
                StoreKind.HANDLE -> "handles"
                StoreKind.MOTION -> "motions"
                StoreKind.THEME -> "themes"
            }
            return File(File(context.applicationContext.filesDir, "store"), name)
        }

        @Volatile private var instance: StoreInstalls? = null

        fun getInstance(context: Context): StoreInstalls = instance ?: synchronized(this) {
            instance ?: StoreInstalls(context).also { instance = it }
        }
    }
}

/** The installed item of [kind] whose [source] file has the same contents as its applied [copy]. */
private suspend fun findCopied(context: Context, kind: StoreKind, copy: File, source: (String) -> File?): String? =
    withContext(Dispatchers.IO) {
        val candidates = StoreInstalls.getInstance(context).installed.value.values
            .filter { it.kind == kind }
            .mapNotNull { pack -> source(pack.id)?.let { pack.id to it } }
            .filter { (_, file) -> file.length() == copy.length() }
        if (candidates.isEmpty()) return@withContext null
        runCatching {
            val bytes = copy.readBytes()
            candidates.firstOrNull { (_, file) -> file.readBytes().contentEquals(bytes) }?.first
        }.getOrNull()
    }

/** Resolves the files of an installed Store sound pack. */
object StoreSoundPacks {
    val KEYS = listOf("click", "menu_open", "menu_close", "menu_select", "music", "achievement")

    /** [key] is one of [KEYS]. Null when the pack or that sound is not installed. */
    fun file(context: Context, packId: String, key: String): File? {
        if (!StoreInstalls.ID_PATTERN.matches(packId) || key !in KEYS) return null
        return fileIn(File(StoreInstalls.kindDirectory(context, StoreKind.SOUNDS), packId), key)
    }

    /** The [key] sound inside an unpacked pack [directory] (installed or preview); null when absent. */
    fun fileIn(directory: File, key: String): File? {
        if (key !in KEYS) return null
        return listOf("ogg", "wav").map { File(directory, "$key.$it") }.firstOrNull { it.isFile && it.length() > 0L }
    }

    /** The installed pack whose achievement sound is the custom trophy sound now; that sound is a copy, found by its contents. */
    suspend fun appliedAchievementId(context: Context, soundPath: String?): String? {
        val copy = soundPath?.let(::File)?.takeIf(File::isFile) ?: return null
        return findCopied(context, StoreKind.SOUNDS, copy) { id -> file(context, id, "achievement") }
    }

    /** Which parts the installed pack contains: any of "music", "click", "menu", "achievement". */
    fun contents(context: Context, packId: String): Set<String> = buildSet {
        if (file(context, packId, "music") != null) add("music")
        if (file(context, packId, "click") != null) add("click")
        if (listOf("menu_open", "menu_close", "menu_select").any { file(context, packId, it) != null }) add("menu")
        if (file(context, packId, "achievement") != null) add("achievement")
    }
}

/** Resolves the picture of an installed Store wallpaper. */
object StoreWallpapers {
    fun image(context: Context, id: String): File? {
        if (!StoreInstalls.ID_PATTERN.matches(id)) return null
        val directory = File(StoreInstalls.kindDirectory(context, StoreKind.WALLPAPER), id)
        return StorePackageInstaller.WALLPAPER_IMAGES.map { File(directory, it) }.firstOrNull { it.isFile && it.length() > 0L }
    }

    /**
     * The installed wallpaper that is the home background at [backgroundPath] now, for the Store and the settings
     * alike. The background is a copy of the package's picture, so it is found by its contents, not by a saved id.
     */
    suspend fun appliedId(context: Context, backgroundPath: String?): String? {
        val copy = backgroundPath?.let(::File)?.takeIf(File::isFile) ?: return null
        return findCopied(context, StoreKind.WALLPAPER, copy) { id -> image(context, id) }
    }
}

/** Resolves the font file of an installed Store font. */
object StoreFontPacks {
    fun file(context: Context, fontId: String): File? {
        if (!StoreInstalls.ID_PATTERN.matches(fontId)) return null
        val directory = File(StoreInstalls.kindDirectory(context, StoreKind.FONT), fontId)
        return listOf("font.ttf", "font.otf").map { File(directory, it) }.firstOrNull { it.isFile && it.length() > 0L }
    }
}
