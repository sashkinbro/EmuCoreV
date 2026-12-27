// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.files

import android.content.Context
import androidx.annotation.StringRes
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Build
import androidx.compose.material.icons.rounded.Code
import androidx.compose.material.icons.rounded.EmojiEvents
import androidx.compose.material.icons.rounded.History
import androidx.compose.material.icons.rounded.Lock
import androidx.compose.material.icons.rounded.Save
import androidx.compose.material.icons.rounded.SportsEsports
import androidx.compose.material.icons.rounded.Storage
import androidx.compose.material.icons.rounded.Texture
import androidx.compose.ui.graphics.vector.ImageVector
import com.sbro.emucorev.R
import com.sbro.emucorev.core.EmulatorStorage
import com.sbro.emucorev.data.files.AppFileStore
import java.io.File

/** A folder of the app that the file manager calls by what it is for. */
internal class AppFilePlace(
    val folder: File,
    @param:StringRes val title: Int,
    val icon: ImageVector,
    /** Written by the app itself: the user can look and copy, nothing more. */
    val service: Boolean = false
)

/** The app's own folders that the file manager opens. */
internal class AppFilePlaces(
    /** What the first page shows after the places: the rest of this folder. New files on that page go here. */
    val root: File,
    val places: List<AppFilePlace>,
    /** More folders that have to stay where they are. */
    fixed: List<File> = emptyList()
) {
    val store = AppFileStore(
        roots = listOf(root) + places.map { it.folder },
        fixed = places.map { it.folder } + fixed,
        readOnly = places.filter { it.service }.map { it.folder }
    )

    fun placeOf(folder: File): AppFilePlace? = places.find { it.folder == folder }

    companion object {
        fun of(context: Context): AppFilePlaces {
            val root = EmulatorStorage.storageRoot(context)
            // Stays on the device when the games are on an SD card.
            val runtime = EmulatorStorage.runtimeRoot(context)
            val vita = EmulatorStorage.vitaRoot(context)
            val saves = EmulatorStorage.ux0SaveDataRoot(context)
            // Settings and caches that the app and the core write themselves.
            val service = listOf("config", "cache", "shaderlog", "texturelog").map { File(runtime, it) }.filter(File::isDirectory)
            return AppFilePlaces(
                root,
                listOf(
                    AppFilePlace(saves, R.string.files_place_saves, Icons.Rounded.Save),
                    AppFilePlace(File(runtime, "savestates"), R.string.files_place_states, Icons.Rounded.History),
                    AppFilePlace(EmulatorStorage.ux0AppRoot(context), R.string.files_place_games, Icons.Rounded.SportsEsports),
                    AppFilePlace(File(vita, "ux0/data"), R.string.files_place_gamedata, Icons.Rounded.Storage),
                    AppFilePlace(File(root, "textures"), R.string.files_place_textures, Icons.Rounded.Texture),
                    AppFilePlace(File(saves.parentFile, "trophy"), R.string.files_place_trophies, Icons.Rounded.EmojiEvents),
                    AppFilePlace(File(root, "cheats"), R.string.files_place_cheats, Icons.Rounded.Code),
                    AppFilePlace(File(root, "patch"), R.string.files_place_patches, Icons.Rounded.Build)
                ) + service.map { AppFilePlace(it, R.string.files_place_service, Icons.Rounded.Lock, service = true) },
                fixed = listOf("os0", "vs0", "sa0", "pd0", "ux0/patch", "ux0/addcont").map { File(vita, it) } +
                    listOf("config.yml", "play_time.json").map { File(runtime, it) }
            )
        }
    }
}
