// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import android.content.Context
import android.os.Handler
import android.os.Looper
import android.widget.Toast
import com.sbro.emucorev.R
import com.sbro.emucorev.data.AppPreferences
import java.io.File

/**
 * Core-owned runtime entries that are rebuilt on demand and never contain user data.
 * `config/` is NOT one of them: it holds the per-game settings (config_<TITLE>.xml), which exist
 * nowhere else; wiping it on every core update silently reset every game's settings.
 * `config.yml` is dropped for real: nothing mirrors its core keys any more. A core update writes back only the
 * user's display, input and audio choices (VitaCoreConfigRepository.resetAfterCoreUpdate).
 */
internal val REGENERABLE_CORE_ENTRIES =
    listOf("config.yml", "cache", "shaderlog", "texturelog")

/**
 * Stays through a core update. The core checks every file in it itself (translator, driver and build identity, hash)
 * and drops only what does not fit; without it every game compiles all of its pipelines again after each update,
 * minutes of stutter on a budget phone.
 */
internal const val KEPT_CORE_CACHE = "cache/shaders"

/**
 * Stays too: the places in the code of every game its threads have come to in earlier runs, translated before they come there again.
 * Nothing in it depends on the core: each place carries the word of the game that was there and is left out when that differs.
 * Without it a fight met thousands of untranslated blocks after each update and stood still for 100 ms.
 */
internal const val KEPT_GUEST_CODE = "cache/guest-code"

/**
 * Packages copied here wait for their installation. The first installation after an app update starts the reset itself,
 * so the reset must not delete the very file that is about to be installed. What is orphaned here is removed by
 * EmulatorStorage.prepareRuntime.
 */
internal const val KEPT_INSTALL_STAGING = "cache/install_cache"

private fun keptEntries(runtimeRoot: File): Set<File> =
    setOf(File(runtimeRoot, KEPT_CORE_CACHE), File(runtimeRoot, KEPT_GUEST_CODE), File(runtimeRoot, KEPT_INSTALL_STAGING))

/** Deletes regenerable core entries; the shader cache, the known code of the games, waiting packages and user files (patches, play time, saves) stay. */
internal fun clearRegenerableCoreState(runtimeRoot: File): Int {
    val kept = keptEntries(runtimeRoot)
    var deletedFiles = 0
    for (name in REGENERABLE_CORE_ENTRIES) {
        val entry = File(runtimeRoot, name)
        when {
            entry.isFile -> {
                if (entry.delete()) deletedFiles++
            }
            entry.isDirectory -> {
                entry.walkBottomUp().onEnter { it !in kept }.forEach { child ->
                    if (child == entry || child in kept) return@forEach
                    if (child.isFile) {
                        if (child.delete()) deletedFiles++
                    } else if (child.isDirectory) {
                        child.delete()
                    }
                }
                entry.delete()
            }
        }
    }
    return deletedFiles
}

/**
 * A file that is still there although it had to go. Empty folders do not count: the app start creates them anew at the
 * same time (EmulatorStorage.prepareRuntime), and that used to fail the whole reset now and then.
 */
internal fun isLeftOver(runtimeRoot: File, name: String): Boolean {
    val kept = keptEntries(runtimeRoot)
    return File(runtimeRoot, name).walkTopDown().onEnter { it !in kept }.any { it.isFile }
}

internal enum class CoreUpdateResetAction { NONE, STORE_SILENTLY, RESET_AUTOMATICALLY }

/**
 * Decides how to react to the core fingerprint of the installed build.
 *
 * Fresh installs only record the fingerprint, upgrades reset automatically once per changed core,
 * and an unchanged core does nothing.
 */
internal fun decideCoreUpdateResetAction(
    storedFingerprint: String?,
    currentFingerprint: String?,
    hadExistingInstall: Boolean
): CoreUpdateResetAction {
    if (currentFingerprint.isNullOrBlank()) return CoreUpdateResetAction.NONE
    if (storedFingerprint.isNullOrBlank()) {
        return if (hadExistingInstall) {
            CoreUpdateResetAction.RESET_AUTOMATICALLY
        } else {
            CoreUpdateResetAction.STORE_SILENTLY
        }
    }
    return if (storedFingerprint == currentFingerprint) {
        CoreUpdateResetAction.NONE
    } else {
        CoreUpdateResetAction.RESET_AUTOMATICALLY
    }
}

class CoreMaintenanceRepository(context: Context) {

    private val appContext = context.applicationContext

    /** Shared by navigation, game launch and installers; synchronous work runs on IO. */
    fun ensureCoreUpdated(): Boolean = synchronized(updateLock) {
        val preferences = AppPreferences(appContext)
        val fingerprint = CoreBinaryFingerprint.current(appContext)
        when (decideCoreUpdateResetAction(
            preferences.lastCoreBinaryFingerprint, fingerprint, preferences.onboardingCompleted
        )) {
            CoreUpdateResetAction.STORE_SILENTLY -> {
                preferences.lastCoreBinaryFingerprint = fingerprint
                false
            }
            CoreUpdateResetAction.RESET_AUTOMATICALLY -> {
                VitaCoreConfigRepository(appContext).resetAfterCoreUpdate { resetGeneratedCoreState() }
                // Persist inside the same lock even if the initiating screen was destroyed.
                preferences.lastCoreBinaryFingerprint = fingerprint
                Handler(Looper.getMainLooper()).post {
                    Toast.makeText(appContext, R.string.core_update_reset_done, Toast.LENGTH_SHORT).show()
                }
                true
            }
            CoreUpdateResetAction.NONE -> false
        }
    }

    fun resetGeneratedCoreState(): Int {
        val root = EmulatorStorage.runtimeRoot(appContext)
        val deleted = clearRegenerableCoreState(root)
        check(REGENERABLE_CORE_ENTRIES.none { isLeftOver(root, it) }) {
            "Unable to clear all generated core state"
        }
        return deleted
    }

    private companion object {
        val updateLock = Any()
    }
}
