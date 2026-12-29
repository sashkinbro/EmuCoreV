// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

import com.sbro.emucorev.ui.theme.ThemeMode
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment

@RunWith(RobolectricTestRunner::class)
class AppSettingsResetTest {
    private val app = RuntimeEnvironment.getApplication()

    @Test
    fun choicesGoBackAndTheSetupStays() = runBlocking {
        val preferences = AppPreferences(app)
        val usual = preferences.themeMode
        val quickBar = preferences.showEmulationQuickBar
        preferences.packagesFolderUri = "content://games"
        preferences.onboardingCompleted = true
        preferences.markGameLaunched("PCSE00001")
        preferences.themeMode = ThemeMode.entries.first { it != usual }
        preferences.showEmulationQuickBar = !quickBar
        ControlPreferences(app).setGameMenuHandleLeft(true)
        CustomizationPreferences(app).use { it.setCoverSizePercent(CustomizationSettings.MAX_COVER_SIZE_PERCENT) }

        AppSettingsReset.run(app)

        assertEquals(usual, preferences.themeMode)
        assertEquals(quickBar, preferences.showEmulationQuickBar)
        assertFalse(ControlPreferences(app).gameMenuHandleLeftValue)
        CustomizationPreferences(app).use {
            assertEquals(CustomizationSettings.DEFAULT_COVER_SIZE_PERCENT, it.current.coverSizePercent)
        }
        assertEquals("content://games", preferences.packagesFolderUri)
        assertTrue(preferences.onboardingCompleted)
        assertEquals(listOf("PCSE00001"), preferences.recentGameIds)
    }

    @Test
    fun theOffersOfProKeepTheirPauses() {
        assertTrue(AppPreferences.survivesSettingsReset("pro_promo_hidden_until_library"))
        assertTrue(AppPreferences.survivesSettingsReset("pro_unlocked"))
        assertFalse(AppPreferences.survivesSettingsReset("theme_mode"))
    }
}
