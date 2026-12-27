// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

import android.content.Context
import com.sbro.emucorev.core.EmulatorStorage
import com.sbro.emucorev.core.InstallLeftovers
import com.sbro.emucorev.core.SaveStateRepository
import com.sbro.emucorev.core.TitleIds
import com.sbro.emucorev.core.VitaGameSettingsRepository
import com.sbro.emucorev.core.VitaSfoParser
import java.io.File

class InstalledGameRepository {
    fun loadInstalledGames(context: Context): List<InstalledVitaGame> {
        // The selected storage is missing: its library is unknown, not empty or the fallback's.
        if (EmulatorStorage.isStorageUnavailable(context)) return emptyList()
        val root = EmulatorStorage.ux0AppRoot(context)
        return root.listFiles().orEmpty()
            .filter { it.isDirectory && !InstallLeftovers.isLeftover(it.name) }
            .map { directory ->
                val titleId = directory.name
                val metadata = readInstalledGameMetadata(directory)
                val iconFile = EmulatorStorage.iconPath(context, titleId)
                InstalledVitaGame(
                    titleId = metadata.titleId ?: titleId,
                    title = metadata.title ?: titleId,
                    contentId = metadata.contentId,
                    saveDataId = metadata.saveDataId ?: metadata.titleId ?: titleId,
                    version = metadata.version,
                    category = metadata.category,
                    iconPath = iconFile.takeIf { it.exists() }?.absolutePath,
                    installPath = directory.absolutePath
                )
            }
            .sortedBy { it.title.lowercase() }
    }

    /**
     * Changes when a game was put into the folder of games, taken out of it or replaced, also by a file manager or over a cable
     * while the app was open.
     */
    fun stateOfFolder(context: Context): Int =
        if (EmulatorStorage.isStorageUnavailable(context)) -1 else stateOfFolder(EmulatorStorage.ux0AppRoot(context))

    internal fun stateOfFolder(root: File): Int = root.listFiles(File::isDirectory).orEmpty()
        .filterNot { InstallLeftovers.isLeftover(it.name) }
        .map { it.name to File(it, "sce_sys/param.sfo").lastModified() }
        .sortedBy { it.first }
        .hashCode()

    fun findByTitleId(context: Context, titleId: String): InstalledVitaGame? {
        val safeId = titleId.trim().takeIf(::isSafePathSegment) ?: return null
        val directory = File(EmulatorStorage.ux0AppRoot(context), safeId)
        if (directory.isDirectory) {
            val metadata = readInstalledGameMetadata(directory)
            val resolvedId = metadata.titleId ?: safeId
            if (resolvedId.equals(safeId, ignoreCase = true)) {
                return InstalledVitaGame(
                    titleId = resolvedId,
                    title = metadata.title ?: safeId,
                    contentId = metadata.contentId,
                    saveDataId = metadata.saveDataId ?: resolvedId,
                    version = metadata.version,
                    category = metadata.category,
                    iconPath = File(directory, "sce_sys/icon0.png").takeIf(File::exists)?.absolutePath,
                    installPath = directory.absolutePath
                )
            }
        }
        // Preserve support for nonstandard install folders and case variants.
        return loadInstalledGames(context).firstOrNull { it.titleId.equals(titleId, ignoreCase = true) }
    }

    /**
     * The one deletion path of an installed title, for the app library and the native shell alike.
     * As the firmware's Home "Delete" (applauncher string bd0dd6f9, shown for ux0:app titles: "This
     * application and all related data, including saved data, will be deleted."), it removes the
     * application, its patch, add-on data, license, appmeta and the saved data of every user. Trophy
     * data stays, as on the Vita. The emulator's own data of the title goes with it: quick saves,
     * the per-game configuration and the title's shader/pipeline caches and shader logs.
     */
    fun deleteByTitleId(context: Context, titleId: String): Boolean {
        val safeTitleId = titleId.trim().takeIf(::isSafePathSegment) ?: return false
        val deleted = mutableListOf<File>()
        val failed = mutableListOf<File>()
        val folders = findInstalledGameFolders(context, safeTitleId)
        // a demo or a variant can use the saves of another title: those go with their owner only
        val savesOfOthers = saveDirectoriesOfOthers(context, folders)

        folders.forEach { appFolder ->
            val vitaRoot = appFolder.parentFile?.parentFile?.parentFile ?: return@forEach
            // Read before the application (and its param.sfo) is gone.
            val saveDataId = readInstalledGameMetadata(appFolder).saveDataId
            deleteInstalledGameFiles(
                vitaRoot = vitaRoot,
                titleSegment = appFolder.name,
                deleted = deleted,
                failed = failed
            )
            listOfNotNull(saveDataId, appFolder.name, safeTitleId).distinct()
                .filter(::isSafePathSegment)
                .filterNot { it.uppercase() in savesOfOthers }
                .forEach { segment -> deleteSaveData(vitaRoot, segment, deleted, failed) }
        }

        EmulatorStorage.knownStorageRoots(context).forEach { storageRoot ->
            val vitaRoot = File(storageRoot, "vita")
            deleteInstalledGameFiles(
                vitaRoot = vitaRoot,
                titleSegment = safeTitleId,
                deleted = deleted,
                failed = failed
            )
            if (safeTitleId.uppercase() !in savesOfOthers) deleteSaveData(vitaRoot, safeTitleId, deleted, failed)
            // what a killed install left of the title
            listOf("app", "patch", "addcont").forEach { place ->
                File(vitaRoot, "ux0/$place").listFiles(File::isDirectory).orEmpty()
                    .filter { InstallLeftovers.ownerOf(it.name).equals(safeTitleId, ignoreCase = true) }
                    .forEach { deleteRecursively(it, deleted, failed) }
            }
        }

        // Only for a title that was there: a stray id never wipes emulator data on its own.
        if (deleted.isNotEmpty()) deleteEmulatorTitleData(context, safeTitleId, deleted, failed)

        return deleted.isNotEmpty() && failed.isEmpty() && findInstalledGameFolders(context, safeTitleId).isEmpty()
    }

    private fun saveDirectoriesOfOthers(context: Context, folders: Set<File>): Set<String> =
        EmulatorStorage.knownStorageRoots(context)
            .flatMap { File(it, "vita/ux0/app").listFiles(File::isDirectory).orEmpty().toList() }
            .filter { it !in folders && !InstallLeftovers.isLeftover(it.name) }
            .flatMap { folder ->
                val metadata = readInstalledGameMetadata(folder)
                listOfNotNull(metadata.saveDataId ?: metadata.titleId ?: folder.name)
            }
            .mapTo(mutableSetOf()) { it.uppercase() }

    private fun findInstalledGameFolders(context: Context, titleId: String): Set<File> {
        return EmulatorStorage.knownStorageRoots(context)
            .map { storageRoot -> File(storageRoot, "vita/ux0/app") }
            .flatMap { appRoot -> appRoot.listFiles().orEmpty().filter { it.isDirectory && !InstallLeftovers.isLeftover(it.name) } }
            .filter { directory ->
                directory.name.equals(titleId, ignoreCase = true) ||
                    VitaSfoParser.parse(File(directory, "sce_sys/param.sfo"))
                        .titleId
                        ?.equals(titleId, ignoreCase = true) == true
            }
            .toSet()
    }

    /** Everything a game left on the memory card, without the saves. */
    internal fun pathsOfGame(titleSegment: String): List<String> = listOf(
        "ux0/app/$titleSegment",
        "ux0/appmeta/$titleSegment",
        "ux0/patch/$titleSegment",
        "ux0/addcont/$titleSegment",
        "ux0/license/app/$titleSegment",
        // its translations, in use and put aside
        "ux0/rePatch/$titleSegment",
        "ux0/reAddcont/$titleSegment",
        "ux0/rePatch/.off/$titleSegment")

    private fun deleteInstalledGameFiles(
        vitaRoot: File,
        titleSegment: String,
        deleted: MutableList<File>,
        failed: MutableList<File>
    ) {
        if (!isSafePathSegment(titleSegment)) return
        pathsOfGame(titleSegment).forEach { relativePath ->
            deleteRecursively(File(vitaRoot, relativePath), deleted, failed)
        }
    }

    /** ux0:user/<every user>/savedata/<savedata directory>. */
    private fun deleteSaveData(
        vitaRoot: File,
        saveDataSegment: String,
        deleted: MutableList<File>,
        failed: MutableList<File>
    ) {
        if (!isSafePathSegment(saveDataSegment)) return
        File(vitaRoot, "ux0/user").listFiles().orEmpty()
            .filter(File::isDirectory)
            .forEach { user -> deleteRecursively(File(user, "savedata/$saveDataSegment"), deleted, failed) }
    }

    /** Quick saves, per-game configuration, shader/pipeline caches and shader logs of the title. */
    private fun deleteEmulatorTitleData(
        context: Context,
        titleId: String,
        deleted: MutableList<File>,
        failed: MutableList<File>
    ) {
        val runtimeRoot = EmulatorStorage.runtimeRoot(context)
        val cacheRoot = EmulatorStorage.cacheRoot(context)
        buildList {
            add(SaveStateRepository(context).slotsDirectory(titleId))
            if (TitleIds.isValid(titleId)) add(VitaGameSettingsRepository(context).customConfigFile(titleId))
            // The core keys them by title id: cache/shaders/<id> holds the shader and pipeline caches.
            add(File(cacheRoot, "shaders/$titleId"))
            add(File(cacheRoot, "shaderlog/$titleId"))
            add(File(runtimeRoot, "shaderlog/$titleId"))
        }.forEach { deleteRecursively(it, deleted, failed) }
    }

    private fun deleteRecursively(
        target: File,
        deleted: MutableList<File>,
        failed: MutableList<File>
    ) {
        if (!target.exists()) return
        val removed = runCatching { target.deleteRecursively() }.getOrDefault(false)
        if (removed && !target.exists()) {
            deleted += target
        } else {
            failed += target
        }
    }

    private fun isSafePathSegment(value: String): Boolean {
        return value.isNotBlank() &&
            value != "." &&
            value != ".." &&
            value.none { it == '/' || it == '\\' || it == File.separatorChar }
    }
}
