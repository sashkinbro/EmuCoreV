// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

import android.content.Context
import androidx.core.content.edit
import com.sbro.emucorev.core.VitaCoreConfigRepository
import com.sbro.emucorev.core.input.RearTouchProfile
import com.sbro.emucorev.core.input.RearTouchProfileRepository
import com.sbro.emucorev.ui.emulation.TouchControlLayoutRepository
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

/**
 * "Reset all settings" of the side menu: the app, its look, its controls and the core as after the first start.
 * Games, saves, folders and the settings that single games have of their own are left alone.
 * The caller applies the language, for that starts the screens anew.
 */
object AppSettingsReset {
    suspend fun run(context: Context) {
        val app = context.applicationContext
        withContext(Dispatchers.IO) {
            VitaCoreConfigRepository(app).resetToDefaults()
            CustomizationFileStore(app).clear()
            CustomizationPreferences(app).use(CustomizationPreferences::reset)
            PerformanceStatsPreferences(app).use(PerformanceStatsPreferences::reset)
            app.getSharedPreferences(ControlPreferences.PREFS_NAME, Context.MODE_PRIVATE).edit { clear() }
            InputRemapRepository(app).setGlobal(InputRemapProfile())
            RearTouchProfileRepository(app).saveGlobal(RearTouchProfile())
            TouchControlLayoutRepository(app) { null }.resetGlobal()
            app.getSharedPreferences("emucorev_library_ui", Context.MODE_PRIVATE).edit { clear() }
            AppPreferences(app).resetSettings()
        }
        CoverArtRepository.get(app).setStyle(VitaCoverStyle.THREE_D)
    }
}
