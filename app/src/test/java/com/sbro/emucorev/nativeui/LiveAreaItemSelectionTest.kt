// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

package com.sbro.emucorev.nativeui

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test
import org.w3c.dom.Element
import java.util.Locale
import javax.xml.parsers.DocumentBuilderFactory

/**
 * Firmware liveitem choice (livespace_db FUN_81019ae2 / FUN_8101c116, shell FUN_811a364c) on the
 * structure of two real templates: Resistance: Burning Skies trial PCSF00003 (no default item,
 * the en-gb <lang> commented out) and Tearaway trial PCSA00144 (multi="o", a default="on" item).
 */
class LiveAreaItemSelectionTest {
    private val pcsf00003 = """
        <livearea style="a3" format-ver="01.01" content-rev="1">
          <frame id="frame4">
            <liveitem><lang>ru</lang><text><str>Пробная версия </str></text></liveitem>
            <liveitem><lang>pl</lang><text><str>Wersja próbna</str></text></liveitem>
            <liveitem><lang>no</lang><text><str>Prøveversjon </str></text></liveitem>
            <liveitem><lang>fi</lang><text><str>Kokeiluversio</str></text></liveitem>
            <liveitem><lang>sv</lang><text><str>Demoversion </str></text></liveitem>
            <liveitem><lang>da</lang><text><str>Prøveversion</str></text></liveitem>
            <liveitem><!-- <lang>en-gb</lang> --><text><str>Trial Version</str></text></liveitem>
          </frame>
        </livearea>
    """.trimIndent()

    private val pcsa00144 = """
        <livearea content-rev="1000000" format-ver="01.03" style="a3">
          <frame id="frame1" autoflip="0" multi="o">
            <liveitem><image origin="frame">trial.png</image><lang>es</lang><text><str>¡Comprar ahora!</str></text></liveitem>
            <liveitem><image origin="frame">trial.png</image><lang>fr</lang><text><str>Acheter maintenant !</str></text></liveitem>
            <liveitem><image origin="frame">trial.png</image><lang>pt-br</lang><text><str>Comprar agora!</str></text></liveitem>
            <liveitem default="on"><image origin="frame">trial.png</image><text><str>Buy now!</str></text></liveitem>
          </frame>
          <gate><startup-image default="on">en/startup.png</startup-image></gate>
        </livearea>
    """.trimIndent()

    private fun frame(xml: String): Element {
        val document = DocumentBuilderFactory.newInstance().newDocumentBuilder()
            .parse(xml.byteInputStream(Charsets.UTF_8))
        return document.getElementsByTagName("frame").item(0) as Element
    }

    private fun shown(xml: String, locale: String): String? =
        LiveAreaItemSelection.shownItem(frame(xml), VitaLanguage.forLocale(Locale.forLanguageTag(locale)))
            ?.getElementsByTagName("str")?.item(0)?.textContent

    private fun stored(xml: String, locale: String): List<String> =
        LiveAreaItemSelection.storedItems(frame(xml), VitaLanguage.forLocale(Locale.forLanguageTag(locale)))
            .map { it.getElementsByTagName("str").item(0).textContent }

    @Test fun resistanceShowsOneItemPerLanguage() {
        // Russian: its own item comes first; the untagged item is stored too (it has no condition)
        // and only follows on an autoflip.
        assertEquals(listOf("Пробная версия ", "Trial Version"), stored(pcsf00003, "ru"))
        assertEquals("Пробная версия ", shown(pcsf00003, "ru"))
        assertEquals("Trial Version", shown(pcsf00003, "en"))
        assertEquals("Trial Version", shown(pcsf00003, "es"))
        // Ukrainian is no Vita language: English.
        assertEquals("Trial Version", shown(pcsf00003, "uk"))
        assertEquals(listOf("Trial Version"), stored(pcsf00003, "uk"))
    }

    @Test fun tearawayFallsBackToTheDefaultItemOnly() {
        assertEquals(listOf("¡Comprar ahora!"), stored(pcsa00144, "es"))
        assertEquals("¡Comprar ahora!", shown(pcsa00144, "es"))
        assertEquals("Buy now!", shown(pcsa00144, "en"))
        assertEquals("Buy now!", shown(pcsa00144, "ru"))
        assertEquals("Buy now!", shown(pcsa00144, "uk"))
        assertEquals(listOf("Buy now!"), stored(pcsa00144, "uk"))
    }

    @Test fun languageCodesMatchExactlyLikeTheFirmwareTable() {
        // pt-br and pt are different system languages; en-gb is not en.
        assertEquals("Comprar agora!", shown(pcsa00144, "pt-BR"))
        assertEquals("Buy now!", shown(pcsa00144, "pt-PT"))
        assertEquals(18, VitaLanguage.forLocale(Locale.UK))
        assertEquals("en-gb", VitaLanguage.liveAreaCode(18))
        assertEquals("ch", VitaLanguage.liveAreaCode(VitaLanguage.forLocale(Locale.TRADITIONAL_CHINESE)))
        assertEquals("zh", VitaLanguage.liveAreaCode(VitaLanguage.forLocale(Locale.SIMPLIFIED_CHINESE)))
    }

    @Test fun excludeLangAndOversizedFrames() {
        val xml = """
            <livearea><frame id="frame1">
              <liveitem><exclude-lang>ru</exclude-lang><text><str>not ru</str></text></liveitem>
              <liveitem default="on"><text><str>default</str></text></liveitem>
            </frame></livearea>
        """.trimIndent()
        assertEquals("not ru", shown(xml, "en"))
        assertEquals("default", shown(xml, "ru"))
        val six = "<livearea><frame id=\"f\">" + (1..6).joinToString("") { "<liveitem><text><str>$it</str></text></liveitem>" } +
            "</frame></livearea>"
        assertNull(shown(six, "en"))
    }
}
