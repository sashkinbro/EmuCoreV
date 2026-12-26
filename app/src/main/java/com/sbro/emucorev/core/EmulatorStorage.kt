// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import android.content.Context
import android.os.Environment
import com.sbro.emucorev.data.AppPreferences
import java.io.File

data class VitaStorageLocation(
    val rootPath: String,
    val vitaPath: String,
    val removable: Boolean,
    val selected: Boolean,
)

data class StorageMigrationResult(
    val sourceRootPath: String,
    val targetRootPath: String,
    val copiedFiles: Int = 0,
    val skippedFiles: Int = 0
)

data class StorageMigrationProgress(
    val sourceRootPath: String,
    val targetRootPath: String,
    val copiedFiles: Int,
    val skippedFiles: Int,
    val totalFiles: Int,
    val currentPath: String?
)

object EmulatorStorage {
    const val DEFAULT_USER_ID = "00"
    const val LEGACY_SAVE_DATA_SEGMENT = "savedata"

    /**
     * Stable location for configuration, logs, patches and transient cache.
     * Only the large Vita filesystem is allowed to move to removable storage.
     */
    fun runtimeRoot(context: Context): File {
        return (context.getExternalFilesDir(null) ?: context.filesDir).apply { mkdirs() }
    }

    /**
     * Outcome of resolving the user's selected storage root. [selectedUnavailable] is true when a
     * root was selected but is currently missing (for example an ejected SD card): [rootPath] is
     * then only a read-only fallback and no Vita tree may be created there.
     */
    internal data class StorageRootDecision(val rootPath: String?, val selectedUnavailable: Boolean)

    internal fun decideStorageRoot(
        selectedPath: String?,
        availableRoots: List<String>,
        selectedMediaUsable: Boolean = true
    ): StorageRootDecision {
        val selected = selectedPath?.takeIf { it.isNotBlank() }
            ?: return StorageRootDecision(availableRoots.firstOrNull(), false)
        return if (selected in availableRoots && selectedMediaUsable) {
            StorageRootDecision(selected, false)
        } else {
            StorageRootDecision(availableRoots.firstOrNull(), true)
        }
    }

    /** Mounted or unknown (internal/app-private paths report unknown) media can be written to. */
    internal fun isMediaStateUsable(state: String?): Boolean =
        state == null || state == Environment.MEDIA_MOUNTED || state == Environment.MEDIA_UNKNOWN

    private fun resolveStorage(context: Context): StorageRootDecision {
        val roots = availableStorageRoots(context)
        val selectedPath = AppPreferences(context).vitaStorageRootPath?.let { File(it).absolutePath }
        val usable = selectedPath == null || runCatching {
            isMediaStateUsable(Environment.getExternalStorageState(File(selectedPath)))
        }.getOrDefault(true)
        return decideStorageRoot(selectedPath, roots.map { it.absolutePath }, usable)
    }

    fun storageRoot(context: Context): File {
        val path = resolveStorage(context).rootPath
        return path?.let(::File) ?: context.filesDir
    }

    /** True when a storage root was selected but is missing, so nothing may be created on a fallback. */
    fun isStorageUnavailable(context: Context): Boolean = resolveStorage(context).selectedUnavailable

    private fun ensureDirectory(context: Context, directory: File): File {
        if (!isStorageUnavailable(context)) directory.mkdirs()
        return directory
    }

    private fun availableStorageRoots(context: Context): List<File> {
        val roots = linkedMapOf<String, File>()
        context.getExternalFilesDir(null)?.let { roots[it.absolutePath] = it }
        context.getExternalFilesDirs(null).filterNotNull().forEach { root ->
            roots[root.absolutePath] = root
        }
        if (roots.isEmpty()) {
            roots[context.filesDir.absolutePath] = context.filesDir
        }
        return roots.values.toList()
    }

    fun knownStorageRoots(context: Context): List<File> = availableStorageRoots(context)

    fun availableStorageLocations(context: Context): List<VitaStorageLocation> {
        val selectedRoot = storageRoot(context).absolutePath
        return availableStorageRoots(context).map { root ->
            VitaStorageLocation(
                rootPath = root.absolutePath,
                vitaPath = File(root, "vita").absolutePath,
                removable = runCatching { Environment.isExternalStorageRemovable(root) }.getOrDefault(false),
                selected = root.absolutePath == selectedRoot
            )
        }
    }

    fun selectStorageRoot(
        context: Context,
        rootPath: String,
        migrateExistingData: Boolean = false,
        onMigrationProgress: ((StorageMigrationProgress) -> Unit)? = null
    ): StorageMigrationResult {
        val selectedRoot = availableStorageRoots(context).firstOrNull { it.absolutePath == rootPath }
            ?: return StorageMigrationResult(
                sourceRootPath = storageRoot(context).absolutePath,
                targetRootPath = storageRoot(context).absolutePath
            )
        val previousRoot = storageRoot(context)
        migrateLegacyRuntimeData(context, previousRoot)
        val migration = if (migrateExistingData && previousRoot.absolutePath != selectedRoot.absolutePath) {
            migrateRuntimeData(previousRoot, selectedRoot, onMigrationProgress)
        } else {
            StorageMigrationResult(
                sourceRootPath = previousRoot.absolutePath,
                targetRootPath = selectedRoot.absolutePath
            )
        }
        migrateLegacyCacheRoot(context)
        AppPreferences(context).vitaStorageRootPath = selectedRoot.absolutePath
        prepareRuntime(context)
        return migration
    }

    fun vitaRoot(context: Context): File {
        return ensureDirectory(context, File(storageRoot(context), "vita"))
    }

    fun cacheRoot(context: Context): File {
        return File(runtimeRoot(context), "cache").apply { mkdirs() }
    }

    /**
     * Staging area for install payloads (PKG/VPK/ZIP).
     *
     * These are game-sized, so they must follow the user's selected storage
     * root instead of always landing on internal storage. Keeping this separate
     * from [cacheRoot] means small runtime data (logs, shader cache, patches)
     * stays on stable internal storage while bulk transfers go to the SD card.
     */
    fun installStagingRoot(context: Context): File {
        return ensureDirectory(context, File(storageRoot(context), "cache/install_cache"))
    }

    /** Where a firmware package waits between its download and its installation. */
    fun firmwareDownloadDirectory(context: Context): File =
        File(context.getExternalFilesDir(Environment.DIRECTORY_DOWNLOADS) ?: context.cacheDir, "firmware-downloads")

    /** Deletes [path] if it is a package this app downloaded, never a file of the user's. */
    fun deleteDownloadedFirmware(context: Context, path: String) {
        val _ = runCatching {
            val file = File(path).canonicalFile
            if (file.parentFile == firmwareDownloadDirectory(context).canonicalFile) file.delete()
        }
    }

    fun prepareRuntime(context: Context) {
        val runtimeRoot = runtimeRoot(context)
        val storageUnavailable = isStorageUnavailable(context)
        migrateLegacyRuntimeData(context, storageRoot(context))
        val vitaRoot = vitaRoot(context)
        val cacheRoot = cacheRoot(context)
        val vitaTree = if (storageUnavailable) emptyList() else listOf(
            vitaRoot,
            File(vitaRoot, "ux0"),
            File(vitaRoot, "ux0/app"),
            File(vitaRoot, "ux0/data"),
            File(vitaRoot, "ux0/user"),
            File(vitaRoot, "vs0")
        )
        (vitaTree + listOf(
            cacheRoot,
            File(runtimeRoot, "shaderlog"),
            File(runtimeRoot, "texturelog"),
            File(runtimeRoot, "patch"),
            File(runtimeRoot, "config"),
            File(cacheRoot, "shaders"),
            File(cacheRoot, "logs")
        )).forEach { directory ->
            if (!directory.exists()) {
                directory.mkdirs()
            }
        }

        if (!storageUnavailable) purgeOrphanedInstallStaging(context)
    }

    /**
     * Removes install payloads left behind by earlier versions.
     *
     * Staging used to live on internal storage and was never cleaned up, so a
     * single game install could strand several GB there. Both the legacy
     * internal location and the current one are swept, since a staged file only
     * ever needs to outlive the install that created it.
     */
    private fun purgeOrphanedInstallStaging(context: Context) {
        // An install in another process (or an earlier prepareRuntime caller) may be using the
        // staging directories right now; only a stale or absent marker means they are orphaned.
        if (isInstallMarkerActive(installMarker(context).lastModified(), System.currentTimeMillis())) return
        val stagingDirs = buildSet {
            add(File(runtimeRoot(context), "cache/install_cache"))
            add(File(storageRoot(context), "cache/install_cache"))
        }

        stagingDirs.forEach { dir ->
            val _ = runCatching {
                if (!dir.isDirectory) return@runCatching
                dir.listFiles()?.forEach { staged ->
                    if (staged.isFile) staged.delete() else staged.deleteRecursively()
                }
            }
        }
    }

    private const val INSTALL_MARKER_NAME = "install_in_progress"
    internal const val INSTALL_MARKER_STALE_MS = 30 * 60 * 1000L

    private fun installMarker(context: Context) = File(runtimeRoot(context), INSTALL_MARKER_NAME)

    /** An install heartbeat is live while it was refreshed within [INSTALL_MARKER_STALE_MS]. */
    internal fun isInstallMarkerActive(lastModifiedMs: Long, nowMs: Long): Boolean =
        lastModifiedMs > 0L && nowMs - lastModifiedMs < INSTALL_MARKER_STALE_MS

    /** Marks an install as running (and refreshes the heartbeat); staging purges skip meanwhile. */
    fun touchInstallInProgress(context: Context) {
        val _ = runCatching { installMarker(context).writeText(System.currentTimeMillis().toString()) }
    }

    fun clearInstallInProgress(context: Context) {
        val _ = runCatching { installMarker(context).delete() }
    }

    fun ux0AppRoot(context: Context): File = ensureDirectory(context, File(vitaRoot(context), "ux0/app"))

    /** Summary of a cache clear, in bytes freed and files removed. */
    data class CacheClearResult(
        val bytesFreed: Long,
        val filesRemoved: Int
    )

    /**
     * Reports the size of caches that [clearCaches] would remove.
     */
    fun cacheSizeBytes(context: Context): Long =
        clearableCacheDirs(context).sumOf { dir ->
            runCatching {
                if (!dir.isDirectory) 0L
                else dir.walkTopDown().filter { it.isFile }.sumOf { it.length() }
            }.getOrDefault(0L)
        }

    /**
     * Deletes regenerable caches only.
     *
     * Shader/texture caches, logs and install staging are all rebuilt on demand,
     * so removing them is always safe. Saves, installed games, firmware,
     * trophies, settings and GPU drivers are deliberately untouched.
     */
    fun clearCaches(context: Context): CacheClearResult {
        var bytesFreed = 0L
        var filesRemoved = 0

        clearableCacheDirs(context).forEach { dir ->
            val _ = runCatching {
                if (!dir.isDirectory) return@runCatching
                dir.listFiles()?.forEach { entry ->
                    val size = if (entry.isFile) {
                        entry.length()
                    } else {
                        entry.walkTopDown().filter { it.isFile }.sumOf { it.length() }
                    }
                    val count = if (entry.isFile) {
                        1
                    } else {
                        entry.walkTopDown().count { it.isFile }
                    }
                    val deleted = if (entry.isFile) entry.delete() else entry.deleteRecursively()
                    if (deleted) {
                        bytesFreed += size
                        filesRemoved += count
                    }
                }
            }
        }

        // Recreate the directory skeleton so the core does not have to.
        prepareRuntime(context)

        return CacheClearResult(bytesFreed = bytesFreed, filesRemoved = filesRemoved)
    }

    /**
     * Cache directories that are safe to delete.
     *
     * Both storage roots are covered because the selected root may have changed
     * since the cache was written.
     */
    private fun clearableCacheDirs(context: Context): List<File> {
        val runtimeRoot = runtimeRoot(context)
        val storageRoot = storageRoot(context)
        return buildSet {
            add(File(runtimeRoot, "cache"))
            add(File(storageRoot, "cache"))
            add(File(runtimeRoot, "shaderlog"))
            add(File(runtimeRoot, "texturelog"))
            add(context.cacheDir)
            context.externalCacheDir?.let(::add)
        }.toList()
    }

    fun ux0UserRoot(context: Context): File = ensureDirectory(context, File(vitaRoot(context), "ux0/user"))

    /**
     * The emulator mounts savedata0: at ux0:user/<active user>/savedata and only
     * reads that directory, so saves must live under the active user. Without a
     * user.xml the native core creates user [DEFAULT_USER_ID] on first launch.
     */
    fun activeUserId(context: Context): String {
        val userDirectories = ux0UserRoot(context).listFiles().orEmpty()
            .filter { it.isDirectory && it.name != LEGACY_SAVE_DATA_SEGMENT }
            .filter { File(it, "user.xml").isFile }
            .map(File::getName)
        return resolveActiveUserId(readConfiguredUserId(context), userDirectories)
    }

    /**
     * Mirrors the native core: the configured user wins while it still exists,
     * otherwise the first (sorted) user with a user.xml is activated, matching
     * std::map iteration order in app::ensure_current_user. With no users at
     * all the core creates [DEFAULT_USER_ID].
     */
    internal fun resolveActiveUserId(configuredId: String?, userDirectories: List<String>): String {
        val configured = configuredId?.takeIf(String::isNotBlank)
        if (configured != null && userDirectories.contains(configured)) return configured
        return userDirectories.minOrNull() ?: DEFAULT_USER_ID
    }

    fun ux0SaveDataRoot(context: Context, userId: String? = null): File {
        val userSegment = userId?.takeIf(String::isNotBlank) ?: activeUserId(context)
        return ensureDirectory(context, File(ux0UserRoot(context), "$userSegment/savedata"))
    }

    private fun readConfiguredUserId(context: Context): String? {
        val configFile = File(runtimeRoot(context), "config.yml")
        if (!configFile.isFile) return null
        return runCatching { parseConfiguredUserId(configFile.readLines()) }.getOrNull()
    }

    internal fun parseConfiguredUserId(lines: List<String>): String? =
        lines.map(String::trim)
            .firstOrNull { it.startsWith("user-id:") }
            ?.substringAfter(':')
            ?.trim()
            ?.trim('"', '\'')
            ?.takeIf { it.isNotBlank() && it != "." && it != ".." && it.none(::isPathSeparatorChar) }

    /** Base firmware is complete (key files + completion marker); see [FirmwareInstallState]. */
    fun hasInstalledFirmware(context: Context): Boolean =
        FirmwareInstallState.isFirmwareInstalled(vitaRoot(context))

    /** The fonts/update package (sa0) is complete; see [FirmwareInstallState]. */
    fun hasInstalledFirmwareUpdate(context: Context): Boolean =
        FirmwareInstallState.isFontPackageInstalled(vitaRoot(context))

    fun iconPath(context: Context, titleId: String): File =
        File(ux0AppRoot(context), "$titleId/sce_sys/icon0.png")

    fun paramSfoPath(context: Context, titleId: String): File =
        File(ux0AppRoot(context), "$titleId/sce_sys/param.sfo")

    private fun migrateRuntimeData(
        sourceRoot: File,
        targetRoot: File,
        onProgress: ((StorageMigrationProgress) -> Unit)?
    ): StorageMigrationResult {
        if (!sourceRoot.exists() || sourceRoot.absolutePath == targetRoot.absolutePath) {
            return StorageMigrationResult(sourceRoot.absolutePath, targetRoot.absolutePath)
        }
        targetRoot.mkdirs()
        val migrationItems = listOf("vita")
        val totalFiles = migrationItems.sumOf { name -> File(sourceRoot, name).countFiles() }
        onProgress?.invoke(
            StorageMigrationProgress(
                sourceRootPath = sourceRoot.absolutePath,
                targetRootPath = targetRoot.absolutePath,
                copiedFiles = 0,
                skippedFiles = 0,
                totalFiles = totalFiles,
                currentPath = null
            )
        )
        var copied = 0
        var skipped = 0
        migrationItems.forEach { name ->
            val source = File(sourceRoot, name)
            if (source.exists()) {
                copyMissing(source, File(targetRoot, name)) { copiedDelta, skippedDelta, current ->
                    copied += copiedDelta
                    skipped += skippedDelta
                    onProgress?.invoke(
                        StorageMigrationProgress(
                            sourceRootPath = sourceRoot.absolutePath,
                            targetRootPath = targetRoot.absolutePath,
                            copiedFiles = copied,
                            skippedFiles = skipped,
                            totalFiles = totalFiles,
                            currentPath = current.relativeToOrSelf(sourceRoot).path
                        )
                    )
                }
            }
        }
        return StorageMigrationResult(
            sourceRootPath = sourceRoot.absolutePath,
            targetRootPath = targetRoot.absolutePath,
            copiedFiles = copied,
            skippedFiles = skipped
        )
    }

    private fun copyMissing(
        source: File,
        target: File,
        onFileVisited: (copiedDelta: Int, skippedDelta: Int, current: File) -> Unit
    ): Pair<Int, Int> {
        if (source.isDirectory) {
            if (!target.exists()) {
                target.mkdirs()
            }
            var copied = 0
            var skipped = 0
            source.listFiles().orEmpty().forEach { child ->
                val result = copyMissing(child, File(target, child.name), onFileVisited)
                copied += result.first
                skipped += result.second
            }
            return copied to skipped
        }
        if (target.exists()) {
            onFileVisited(0, 1, source)
            return 0 to 1
        }
        target.parentFile?.mkdirs()
        source.copyTo(target, overwrite = false)
        onFileVisited(1, 0, source)
        return 1 to 0
    }

    private fun File.countFiles(): Int {
        if (!exists()) return 0
        if (isFile) return 1
        return listFiles().orEmpty().sumOf { it.countFiles() }
    }

    private fun migrateLegacyCacheRoot(context: Context) {
        val legacyBase = context.externalCacheDir ?: context.cacheDir
        val legacyCache = File(legacyBase, "vita_cache")
        val targetCache = cacheRoot(context)
        if (legacyCache.exists() && legacyCache.absolutePath != targetCache.absolutePath) {
            copyMissing(legacyCache, targetCache) { _, _, _ -> }
        }
    }

    private fun migrateLegacyRuntimeData(context: Context, legacyRoot: File) {
        val targetRoot = runtimeRoot(context)
        if (!legacyRoot.exists() || legacyRoot.absolutePath == targetRoot.absolutePath) return
        listOf("cache", "patch", "shaderlog", "texturelog", "config.yml", "config", "play_time.json")
            .forEach { name ->
                val source = File(legacyRoot, name)
                if (source.exists()) {
                    copyNewer(source, File(targetRoot, name))
                }
            }
    }

    private fun copyNewer(source: File, target: File) {
        if (source.isDirectory) {
            target.mkdirs()
            source.listFiles().orEmpty().forEach { child ->
                copyNewer(child, File(target, child.name))
            }
            return
        }
        if (target.exists() && target.lastModified() >= source.lastModified()) return
        target.parentFile?.mkdirs()
        source.copyTo(target, overwrite = true)
    }

    private fun isPathSeparatorChar(value: Char): Boolean =
        value == '/' || value == '\\' || value == File.separatorChar

}
