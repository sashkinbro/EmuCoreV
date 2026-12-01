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
        data object Ready : Outcome
        data object MissingFirmware : Outcome
        data object MissingFirmwareUpdate : Outcome
        data object Failed : Outcome
    }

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
            settings.syncEffectiveDriverForLaunch(titleId)
            Outcome.Ready
        } catch (error: Exception) {
            Log.e(TAG, "Launch preparation failed for $titleId", error)
            Outcome.Failed
        }
    }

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
