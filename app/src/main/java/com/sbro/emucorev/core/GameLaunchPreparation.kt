// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import android.content.Context
import android.util.Log

/**
 * Everything a game launch needs before the session starts. It runs only in the Emulator process,
 * so launches from the main app and from the resident native shell process behave identically
 * and use fresh settings (the shell process may have been alive for hours).
 */
internal object GameLaunchPreparation {
    private const val TAG = "GameLaunchPreparation"

    sealed interface Outcome {
        /** [driver]: the custom GPU driver of this launch ("" = system). [refusedDriver]: the chosen one, left out because it kept killing the process. */
        data class Ready(val driver: String = "", val refusedDriver: String? = null, val picture: Picture = Picture()) : Outcome
        data object MissingFirmware : Outcome
        data object MissingFirmwareUpdate : Outcome
        data object Failed : Outcome
    }

    /** What this launch does because the screen stayed black before ([PictureRescue]). [chosenDriver] is the one of the user's settings. */
    data class Picture(val level: Int = PictureRescue.NONE, val settings: String = "", val chosenDriver: String = "", val first: Boolean = false)

    fun prepare(context: Context, titleId: String): Outcome {
        return try {
            CoreMaintenanceRepository(context).ensureCoreUpdated()
            if (!EmulatorStorage.hasInstalledFirmware(context)) return Outcome.MissingFirmware
            if (!EmulatorStorage.hasInstalledFirmwareUpdate(context)) return Outcome.MissingFirmwareUpdate
            // Saves imported by older builds sit in ux0:user/savedata, which
            // the mounted savedata0: never reads. Relocate them before the
            // game starts so transferred saves are actually picked up.
            runCatching { com.sbro.emucorev.data.SaveDataRepository().migrateLegacySaveData(context) }
                .onFailure { error -> Log.w(TAG, "Save data migration failed", error) }
            val settings = VitaGameSettingsRepository(context)
            ensureMeasuredGpuForCustomDriver(context, settings, titleId)
            val guard = DriverStartGuard(context)
            val picture = pictureOf(context, settings.loadProfile(titleId).config, titleId)
            var refused: String? = null
            val driver = settings.syncEffectiveDriverForLaunch(titleId) { name ->
                PictureRescue.systemDriver(picture.level) || guard.failed(name).also { if (it) refused = name }
            }.customDriverName
            refused?.let(guard::refused)
            guard.begin(driver)
            Outcome.Ready(driver, refused, picture)
        } catch (error: Exception) {
            Log.e(TAG, "Launch preparation failed for $titleId", error)
            Outcome.Failed
        }
    }

    private fun pictureOf(context: Context, config: VitaCoreConfig, titleId: String): Picture = runCatching {
        val rescue = PictureRescue(context)
        val shader = com.sbro.emucorev.data.RetroArchShaderSelectionRepository(context).effectiveFor(titleId).toString()
        val key = PictureRescue.settings(config, shader, com.sbro.emucorev.BuildConfig.VERSION_CODE)
        val level = rescue.level(titleId, key)
        val first = rescue.takeFirst(titleId) && PictureRescue.systemDriver(level)
        if (first) PictureRescue.forgetDriverData(EmulatorStorage.runtimeRoot(context), EmulatorStorage.storageRoot(context), titleId)
        Picture(level, key, config.customDriverName, first)
    }.onFailure { Log.w(TAG, "Picture rescue state could not be read", it) }.getOrDefault(Picture())

    /**
     * A custom driver needs a measured GL_RENDERER; this fresh process has none unless the main app
     * persisted one for this build. Bounded; runs on the caller's launch thread, never the main thread.
     */
    private fun ensureMeasuredGpuForCustomDriver(
        context: Context, settings: VitaGameSettingsRepository, titleId: String
    ) {
        if (DeviceGpuInfoProvider.hasMeasured(context)) return
        if (settings.loadProfile(titleId).config.customDriverName.isBlank()) return
        runCatching {
            kotlinx.coroutines.runBlocking {
                kotlinx.coroutines.withTimeoutOrNull(GPU_PROBE_BUDGET_MS) {
                    DeviceGpuInfoProvider.ensureLoaded(context)
                }
            }
        }.onFailure { Log.w(TAG, "GPU probe before driver selection failed", it) }
    }

    private const val GPU_PROBE_BUDGET_MS = 2_000L
}
