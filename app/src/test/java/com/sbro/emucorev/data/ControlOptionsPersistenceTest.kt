package com.sbro.emucorev.data

import kotlinx.serialization.json.Json
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ControlOptionsPersistenceTest {
    private val json = Json { ignoreUnknownKeys = true; encodeDefaults = false }

    @Test fun hotkeysDefaultWhenUnsetAndRoundTrip() {
        assertEquals(ControlPreferences.DEFAULT_HOTKEYS, ControlPreferences.decodeHotkeys(null))
        val map = mapOf(ControlPreferences.HOTKEY_QUICK_SAVE to PadKeys.TRIANGLE, ControlPreferences.HOTKEY_PAUSE to PadKeys.START)
        assertEquals(map, ControlPreferences.decodeHotkeys(ControlPreferences.encodeHotkeys(map)))
        assertEquals(emptyMap<String, Int>(), ControlPreferences.decodeHotkeys(""))
    }

    @Test fun hotkeysRejectUnknownActionsSelectAndGarbage() {
        val decoded = ControlPreferences.decodeHotkeys(
            "quick_save:${PadKeys.R1},bogus:${PadKeys.L1},quick_load:${PadKeys.SELECT},pause:abc,open_menu:${PadKeys.LEFT_STICK_UP},fast_forward:${PadKeys.L1}"
        )
        assertEquals(mapOf(ControlPreferences.HOTKEY_QUICK_SAVE to PadKeys.R1), decoded)
    }

    @Test fun defaultHotkeysUseDistinctPartners() {
        val partners = ControlPreferences.DEFAULT_HOTKEYS.values
        assertEquals(partners.size, partners.toSet().size)
        assertFalse(PadKeys.SELECT in partners)
        assertEquals(ControlPreferences.HOTKEY_ACTIONS.toSet(), ControlPreferences.DEFAULT_HOTKEYS.keys)
        assertTrue(partners.all { it in ControlPreferences.HOTKEY_PARTNERS })
    }

    @Test fun overlayAutoDimIsOnByDefault() {
        assertTrue(ControlPreferences.DEFAULT_OVERLAY_AUTO_DIM_SECONDS in 1..ControlPreferences.MAX_OVERLAY_AUTO_DIM_SECONDS)
        assertEquals(ControlPreferences.DEFAULT_OVERLAY_AUTO_DIM_SECONDS, ControlFeelOverride().autoDimSeconds)
        assertEquals(0, ControlFeelOverride(autoDimSeconds = 0).sanitized().autoDimSeconds)
    }

    @Test fun feelOverrideIsSanitized() {
        val f = ControlFeelOverride(deadzonePercent = 500, response = 9, autoDimSeconds = -3, dimOpacity = 1).sanitized()
        assertEquals(ControlPreferences.MAX_TOUCH_STICK_DEADZONE, f.deadzonePercent)
        assertEquals(ControlPreferences.TOUCH_STICK_RESPONSE_FAST, f.response)
        assertEquals(0, f.autoDimSeconds)
        assertEquals(ControlPreferences.MIN_OVERLAY_DIM_OPACITY, f.dimOpacity)
    }

    @Test fun storeRoundTripsAndOldFilesWithoutFeelStillLoad() {
        val store = InputRemapStore(
            global = InputRemapProfile(swapConfirm = true, turboKeys = setOf(PadKeys.CROSS)),
            games = mapOf("PCSB00245" to InputRemapProfile(buttonRemap = mapOf(PadKeys.L1 to PadKeys.NONE))),
            feel = mapOf("PCSB00245" to ControlFeelOverride(floatingLeft = true, autoDimSeconds = 5))
        )
        val decoded = json.decodeFromString(InputRemapStore.serializer(), json.encodeToString(InputRemapStore.serializer(), store))
        assertEquals(store, decoded)

        val legacy = json.decodeFromString(InputRemapStore.serializer(), """{"global":{"swapSticks":true}}""")
        assertTrue(legacy.global.swapSticks)
        assertTrue(legacy.feel.isEmpty())
        assertEquals(legacy.global, legacy.forGame("unknown"))
        assertEquals(legacy.global, legacy.forGame(null))
        assertNull(legacy.feel["unknown"])
    }
}
