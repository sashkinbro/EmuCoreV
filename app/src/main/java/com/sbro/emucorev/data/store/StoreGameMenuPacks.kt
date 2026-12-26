// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data.store

import android.content.Context
import com.sbro.emucorev.data.GameMenuMotionSpec
import kotlinx.serialization.Serializable
import java.io.File

/**
 * `handle.json` of a `.ecxhandle` package: a skin for the game-menu edge handle. [idle] is drawn at
 * rest; [active], when present, fades in while the handle is pulled. Images are drawn upright for a
 * handle on the right edge and mirrored on the left edge unless [mirror] is false.
 */
@Serializable
internal data class HandleManifest(
    val formatVersion: Int = 0,
    val id: String = "",
    val version: Int = 0,
    val idle: String = "",
    val active: String? = null,
    /** True = draw the images as a mask in the theme's accent colour. */
    val tint: Boolean = false,
    val mirror: Boolean = true,
    /** How the skin reacts when pressed or pulled ([com.sbro.emucorev.ui.emulation.HandleEffect] wire name); unknown = none. */
    val effect: String? = null
)

/** `motion.json` of a `.ecxmotion` package: how the game menu opens and closes. */
@Serializable
internal data class MotionManifest(
    val formatVersion: Int = 0,
    val id: String = "",
    val version: Int = 0,
    val motion: GameMenuMotionSpec? = null
)

/** An installed handle skin resolved to files. Drawing is up to the game-menu handle UI. */
data class HandleSkinFiles(
    val id: String,
    val idle: File,
    val active: File?,
    val tint: Boolean,
    val mirror: Boolean,
    val effect: String? = null
)

object StoreHandleSkins {
    fun load(context: Context, id: String?): HandleSkinFiles? {
        if (id.isNullOrBlank() || !StoreInstalls.ID_PATTERN.matches(id)) return null
        val dir = File(StoreInstalls.kindDirectory(context, StoreKind.HANDLE), id)
        return runCatching {
            val manifest = StoreInstalls.JSON.decodeFromString<HandleManifest>(File(dir, StoreInstalls.HANDLE_JSON).readText())
            fun file(name: String?) = name?.let { File(dir, it) }?.takeIf { it.isFile && it.parentFile == dir }
            val idle = file(manifest.idle) ?: return null
            HandleSkinFiles(id, idle, file(manifest.active), manifest.tint, manifest.mirror, manifest.effect)
        }.getOrNull()
    }
}

object StoreMotions {
    fun load(context: Context, id: String?): GameMenuMotionSpec? {
        if (id.isNullOrBlank() || !StoreInstalls.ID_PATTERN.matches(id)) return null
        val dir = File(StoreInstalls.kindDirectory(context, StoreKind.MOTION), id)
        return runCatching {
            StoreInstalls.JSON.decodeFromString<MotionManifest>(File(dir, StoreInstalls.MOTION_JSON).readText()).motion?.sanitized()
        }.getOrNull()
    }
}
