// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.translations

import com.sbro.emucorev.data.InstalledVitaGame
import com.sbro.emucorev.ui.translations.TranslationManagerViewModel.Companion.hasUpdate
import com.sbro.emucorev.ui.translations.TranslationManagerViewModel.Companion.visible
import com.sbro.emucorev.ui.translations.languageName
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.io.IOException
import java.util.Locale

class TranslationCatalogTest {
    @get:Rule val folder = TemporaryFolder()

    @Test fun aListWithUnknownThingsIsStillRead() {
        val list = TranslationCatalog.parse(
            """{"format":2,"later":{},"translations":[
            {"id":"a-uk","game":"A","language":"uk","titles":[{"id":"PCSB00001","version":"01.01","new":1}],"page":"https://a.b/c","notes":{"en":"Hint","uk":"Підказка"},"future":[1]},
            {"id":"no-page","game":"B","language":"ru"},
            {"id":"../bad","game":"B","language":"ru","page":"https://a.b"},
            {"id":"plain-http","game":"B","language":"ru","page":"http://a.b"},
            {"id":"script","game":"B","language":"ru","page":"javascript:alert(1)"},
            {"id":"no-sum","game":"B","language":"ru","page":"https://a.b","file":{"url":"https://a.b/x.zip","sha256":"12"}},
            {"id":"a-uk","game":"Twice","language":"uk","page":"https://a.b"},
            {"game":"no id"}, 5]}"""
        )
        assertEquals(listOf("a-uk", "no-sum"), list.map { it.id })
        assertNull(list[1].file)
        assertEquals("Підказка", list[0].note(Locale.forLanguageTag("uk-UA")))
        assertEquals("Hint", list[0].note(Locale.JAPANESE))
        assertEquals("01.01", list[0].titleFor("pcsb00001")?.version)
    }

    @Test fun aLanguageIsNamedOnce() {
        for (locale in listOf("en", "uk", "ru", "de", "ja").map(Locale::forLanguageTag)) for (code in listOf("uk", "pt-BR", "zh-Hans", "zh-Hant")) {
            val name = languageName(code, locale)
            val language = Locale.forLanguageTag(code).getDisplayLanguage(locale)
            assertEquals("$name in $locale", 1, name.lowercase(locale).split(language.lowercase(locale)).size - 1)
        }
    }

    @Test fun versionsAreComparedAsNumbers() {
        assertTrue(TranslationCatalog.sameVersion("1.01", "01.01"))
        assertTrue(TranslationCatalog.sameVersion("1.0.0", "1"))
        assertFalse(TranslationCatalog.sameVersion("1.1", "1.01.1"))
        assertFalse(TranslationCatalog.sameVersion("1.00", "1.01"))
    }

    @Test fun theLastListStaysWithoutANetwork() {
        val cache = File(folder.root, "sub/catalog.json")
        val text = """{"format":1,"translations":[{"id":"a","game":"A","language":"uk","page":"https://a.b"}]}"""
        val offline = TranslationCatalogRepository(cache) { throw IOException("offline") }
        assertEquals(0, offline.cached().size)
        cache.parentFile!!.mkdirs()
        cache.writeText(text)
        try {
            offline.load()
            fail("loaded without a network")
        } catch (error: TranslationException) {
            assertEquals(TranslationFailure.NETWORK, error.failure)
        }
        assertEquals("a", offline.cached().single().id)
    }

    @Test fun whatFitsTheGamesOfTheDeviceComesFirst() {
        val list = listOf(entry("a", "Alpha", "ru", "PCSB00009"), entry("z", "Zeta", "uk", "PCSB00001"), entry("m", "Mu", "en", "PCSG00002"))
        val games = listOf(game("PCSB00001"))
        assertEquals(listOf("z", "a", "m"), visible(list, games, "", null, false).map { it.id })
        assertEquals(listOf("z"), visible(list, games, "", null, true).map { it.id })
        assertEquals(listOf("m"), visible(list, games, "", "en", false).map { it.id })
        assertEquals(listOf("a"), visible(list, games, " alp  somebody ", null, false).map { it.id })
        assertEquals(listOf("m"), visible(list, games, "pcsg", null, false).map { it.id })
    }

    @Test fun anUpdateIsOfferedOnlyForAnotherVersion() {
        val installed = InstalledTranslation("PCSB00001", "z", "Zeta", "uk", "1.0", "", "", "z", 1, 1, active = true, byHand = false)
        val entry = entry("z", "Zeta", "uk", "PCSB00001")
        assertNull(hasUpdate(installed, listOf(entry.copy(version = "1.0.0"))))
        assertNull(hasUpdate(installed, listOf(entry)))
        assertEquals("1.1", hasUpdate(installed, listOf(entry.copy(version = "1.1")))?.version)
        assertNull(hasUpdate(installed.copy(catalogId = ""), listOf(entry.copy(version = "1.1"))))
    }

    private fun entry(id: String, game: String, language: String, title: String) =
        CatalogTranslation(id, game, language, listOf(TranslationTitle(title)), authors = "Somebody", page = "https://a.b")

    private fun game(id: String) = InstalledVitaGame(
        titleId = id, title = id, contentId = null, saveDataId = id, version = "01.00", category = null, iconPath = null, installPath = "/ux0/app/$id"
    )
}
