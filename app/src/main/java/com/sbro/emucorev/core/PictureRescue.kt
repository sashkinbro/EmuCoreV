// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import android.content.Context
import android.util.Log
import androidx.core.content.edit
import java.io.File

/**
 * What the next launch of a game does after its screen stayed black (see [PictureWatch]). It belongs to the settings the screen was
 * black with: other settings, another driver or a new version of the app start from the beginning. Used only in the Emulator process.
 */
internal class PictureRescue(context: Context) {
    private val store = context.applicationContext.getSharedPreferences("picture_rescue", Context.MODE_PRIVATE)

    fun level(titleId: String, settings: String): Int =
        if (store.getString("$titleId.settings", null) == settings) store.getInt("$titleId.level", NONE) else NONE

    fun learnedMs(titleId: String): Long = store.getLong("$titleId.learned", 0)

    /** The screen stayed black for [blackMs] at [level]: the next launch goes one step further. On disk before the process ends. */
    fun next(titleId: String, settings: String, level: Int, blackMs: Long) = store.edit(commit = true) {
        putString("$titleId.settings", settings)
        putInt("$titleId.level", (level + 1).coerceAtMost(GAVE_UP))
        putLong("$titleId.black", blackMs)
        putBoolean("$titleId.first", true)
    }

    /** True once per step: the launch right after a black one. */
    fun takeFirst(titleId: String): Boolean = store.getBoolean("$titleId.first", false).also {
        if (it) store.edit(commit = true) { remove("$titleId.first") }
    }

    /**
     * A picture came after [blackMs]. The step that brought it stays, unless the game is only slow to show something (then it was
     * not the step), or the step was a clean start alone.
     */
    fun seen(titleId: String, level: Int, blackMs: Long, customDriver: Boolean) {
        val slowGame = blackMs * 10 >= store.getLong("$titleId.black", Long.MAX_VALUE / 10) * 7
        val keep = (level == STANDARD || level == CLEAN && customDriver) && !slowGame
        val learned = maxOf(learnedMs(titleId), blackMs)
        if (keep || level == NONE && learned == learnedMs(titleId)) return
        store.edit {
            putLong("$titleId.learned", learned)
            if (level != NONE) listOf("settings", "level", "black", "first").forEach { remove("$titleId.$it") }
        }
    }

    companion object {
        const val NONE = 0
        /** A new process, the system driver, nothing kept by the driver for this game. */
        const val CLEAN = 1
        /** [CLEAN] and the standard picture settings, no screen shader. */
        const val STANDARD = 2
        /** Nothing helped: the user's settings again, and no more restarts. */
        const val GAVE_UP = 3

        fun systemDriver(level: Int) = level == CLEAN || level == STANDARD

        /** Everything a picture can depend on. */
        fun settings(config: VitaCoreConfig, screenShader: String, build: Int): String = listOf(
            build, config.customDriverName, config.resolutionMultiplier, config.msaaSamples, config.highAccuracy, config.memoryMapping,
            config.screenFilter, config.frameGeneration, config.vSync, config.anisotropicFiltering, config.asyncPipelineCompilation, config.importTextures, screenShader
        ).joinToString("|")

        /** What a driver left for later starts of [titleId], and the answers of the start-up tests. The game's shaders stay: they are ours. */
        fun forgetDriverData(runtimeRoot: File, storageRoot: File, titleId: String) {
            val pipelines = File(runtimeRoot, "$KEPT_CORE_CACHE/$titleId").walkTopDown().maxDepth(3)
                .filter { it.isFile && it.name.startsWith("pipeline-cache-") }.toList()
            val tests = storageRoot.listFiles { file -> file.isFile && file.name.endsWith("-selftest.cache") }.orEmpty()
            for (file in pipelines + tests) if (!file.delete()) Log.w("PictureRescue", "Could not remove ${file.name}")
        }
    }
}
