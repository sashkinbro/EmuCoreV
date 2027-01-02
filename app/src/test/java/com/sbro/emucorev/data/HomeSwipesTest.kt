// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

import android.content.Context
import com.sbro.emucorev.core.SettingsBackupRepository
import com.sbro.emucorev.core.VitaCoreConfigRepository
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import org.json.JSONObject
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class HomeSwipesTest {
    private val context: Context = RuntimeEnvironment.getApplication()
    private val preferences = AppPreferences(context)
    private val customization = CustomizationPreferences(context)

    @After fun close() = customization.close()

    private fun backup() = SettingsBackupRepository(context, preferences, VitaCoreConfigRepository(context), customization)

    private fun restore(json: JSONObject) {
        backup().restoreJson(json, applyCore = false, applyCustomization = false)
    }

    @Test fun offUntilAskedFor() {
        assertEquals(HomeSwipes(on = false, left = DrawerItemId.VITA_MODE, right = DrawerItemId.APP_SETTINGS), preferences.homeSwipes)
    }

    @Test fun whatIsChosenStays() = runBlocking {
        val chosen = HomeSwipes(on = true, left = null, right = DrawerItemId.ACHIEVEMENTS)
        preferences.homeSwipes = chosen
        assertEquals(chosen, AppPreferences(context).homeSwipes)
        assertEquals("the home screen hears of it", chosen, preferences.homeSwipesFlow.first())
    }

    @Test fun everyPlaceCanBeChosenAndAnUnknownOneIsTheUsual() {
        for (place in HomeSwipes.TARGETS) assertEquals(place, HomeSwipes.target(place.name, null))
        assertNull(HomeSwipes.target(HomeSwipes.NOTHING, DrawerItemId.VITA_MODE))
        assertEquals(DrawerItemId.VITA_MODE, HomeSwipes.target("A_SCREEN_OF_LATER", DrawerItemId.VITA_MODE))
        assertEquals(DrawerItemId.VITA_MODE, HomeSwipes.target(null, DrawerItemId.VITA_MODE))
        assertTrue("the usual places are among those to choose", HomeSwipes.TARGETS.containsAll(listOfNotNull(HomeSwipes().left, HomeSwipes().right)))
    }

    @Test fun theyAreInTheBackup() {
        val chosen = HomeSwipes(on = true, left = DrawerItemId.PROFILE, right = null)
        preferences.homeSwipes = chosen
        val saved = backup().exportJson().toString()
        assertTrue(saved, "homeSwipeLeft" in saved)
        preferences.homeSwipes = HomeSwipes()
        restore(JSONObject(saved))
        assertEquals(chosen, preferences.homeSwipes)
        restore(JSONObject(saved.replace("homeSwipe", "unknown")))
        assertEquals("a backup of a version without them changes nothing", chosen, preferences.homeSwipes)
    }
}
