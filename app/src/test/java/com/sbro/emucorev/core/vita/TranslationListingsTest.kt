// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.vita

import com.sbro.emucorev.R
import com.sbro.emucorev.core.translations.CatalogTranslation
import com.sbro.emucorev.core.translations.InstalledTranslation
import com.sbro.emucorev.core.translations.TranslationPackage
import com.sbro.emucorev.core.translations.TranslationTitle
import com.sbro.emucorev.data.InstalledVitaGame
import com.sbro.emucorev.ui.translations.TranslationManagerState
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import java.util.Locale

/** What the Translations application of the PS Vita mode shows and what its rows do. */
@RunWith(RobolectricTestRunner::class)
@Config(manifest = Config.NONE, sdk = [35])
class TranslationListingsTest {
    private val context = RuntimeEnvironment.getApplication()
    private val listings = TranslationListings(context::getString, Locale.ENGLISH)
    private val game = InstalledVitaGame("PCSB00720", "Titan Souls", null, null, "01.00", null, null, "/ux0/app/PCSB00720")
    private val page = "https://a.b/page"
    private val packed = CatalogTranslation(
        "titan-uk", "Titan Souls", "uk", listOf(TranslationTitle("PCSB00720", "01.01")), "1.0", "Someone", page,
        content = listOf("text"), file = TranslationPackage("https://a.b/x.zip", 1, "0".repeat(64))
    )
    private val linked = CatalogTranslation("titan-ru", "Titan Souls", "ru", listOf(TranslationTitle("PCSB00720")), page = page)
    private val foreign = CatalogTranslation("other", "Other Game", "ru", listOf(TranslationTitle("PCSE00001")), page = page)
    private val installed = InstalledTranslation("PCSB00720", "titan-uk", "Titan Souls", "uk", "0.9", "Someone", page, "titan-uk", 3, 10, active = true, byHand = false)
    private val state = TranslationManagerState(
        games = listOf(game), installed = mapOf("PCSB00720" to listOf(installed)), catalog = listOf(packed, linked, foreign), loading = false
    )

    private fun commands(screen: TranslationScreen, of: TranslationManagerState = state) = listings.of(screen, of)!!.rows.mapNotNull { it.command }

    @Test fun theFirstPageLeadsEverywhere() {
        assertEquals(
            listOf(
                TranslationCommand.Open(TranslationScreen.Catalogue(null)), TranslationCommand.Open(TranslationScreen.Languages),
                TranslationCommand.FromFile(), TranslationCommand.FromFolder,
                TranslationCommand.Open(TranslationScreen.Installed("PCSB00720", "titan-uk"))
            ), commands(TranslationScreen.Root)
        )
        val rows = listings.of(TranslationScreen.Root, state)!!.rows
        assertEquals(listOf("2", "3"), rows.take(2).map { it.item.value })
        assertTrue(rows[1].item.help!!, "%" !in rows[1].item.help!!)
        // nothing installed is said, not left blank
        assertTrue(listings.of(TranslationScreen.Root, TranslationManagerState())!!.rows.last().item.text)
    }

    @Test fun theCatalogueGoesByLanguage() {
        assertEquals(
            listOf("ru", "uk").map { TranslationCommand.Open(TranslationScreen.Catalogue(it)) }, commands(TranslationScreen.Languages)
        )
        assertEquals(listOf("titan-ru", "other").map { TranslationCommand.Open(TranslationScreen.Entry(it)) }, commands(TranslationScreen.Catalogue("ru")))
    }

    @Test fun aLongLanguageComesInParts() {
        val many = state.copy(catalog = List(95) { foreign.copy(id = "e$it") })
        val seen = mutableListOf<TranslationCommand>()
        var screen: TranslationScreen = TranslationScreen.Catalogue("ru")
        while (true) {
            val rows = commands(screen, many)
            assertTrue(rows.size <= TranslationListings.PAGE + 1)
            val next = (rows.last() as TranslationCommand.Open).screen
            if (next is TranslationScreen.Catalogue) { seen += rows.dropLast(1); screen = next } else { seen += rows; break }
        }
        assertEquals(95, seen.distinct().size)
    }

    @Test fun onlyWhatWorksIsOffered() {
        assertEquals(listOf(TranslationCommand.Install(packed, "PCSB00720"), TranslationCommand.Page(page)), commands(TranslationScreen.Entry("titan-uk")))
        assertEquals(listOf(TranslationCommand.Page(page), TranslationCommand.FromFile("PCSB00720", linked)), commands(TranslationScreen.Entry("titan-ru")))
        assertEquals(listOf(TranslationCommand.Page(page)), commands(TranslationScreen.Entry("other")))
        val about = listings.of(TranslationScreen.Entry("titan-uk"), state)!!.rows.first().item.label
        assertTrue(about, context.getString(R.string.translations_other_version, "01.01", "01.00") in about)
    }

    @Test fun anInstalledOneIsSwitchedUpdatedAndDeleted() {
        assertEquals(
            listOf(
                TranslationCommand.Use(installed, false), TranslationCommand.Open(TranslationScreen.Entry("titan-uk")), TranslationCommand.Page(page),
                TranslationCommand.Open(TranslationScreen.Delete("PCSB00720", "titan-uk"))
            ), commands(TranslationScreen.Installed("PCSB00720", "titan-uk"))
        )
        assertEquals(listOf(TranslationCommand.Delete(installed)), commands(TranslationScreen.Delete("PCSB00720", "titan-uk")))
        // after that there is no such page to stay on
        assertNull(listings.of(TranslationScreen.Installed("PCSB00720", "titan-uk"), state.copy(installed = emptyMap())))
    }

    @Test fun withoutTheInternetTheCatalogueSaysSo() {
        val offline = TranslationManagerState(games = listOf(game), loading = false, catalogFailed = true)
        assertEquals(listOf(TranslationCommand.LoadCatalogue), commands(TranslationScreen.Languages, offline))
    }

    @Test fun theGameIsChosenByItsFolder() =
        assertEquals(listOf(TranslationCommand.ChooseGame("PCSB00720")), listings.chooseGame(state).rows.map { it.command })
}
