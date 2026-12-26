// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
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

import java.util.Locale

/**
 * The PS Vita system language the shell shows title content in (LiveArea items, param.sfo
 * titles): the UI language when the Vita has it, English otherwise (Ukrainian, Arabic, Czech,
 * ... have no Vita system language). Indices are SceSystemParamLang (0 Japanese ... 19 Turkish),
 * the suffix of the param.sfo TITLE_xx keys.
 */
object VitaLanguage {
    const val ENGLISH = 1

    /** LiveArea template <lang> codes, in SceSystemParamLang order. */
    private val LIVEAREA_CODES = listOf(
        "ja", "en", "fr", "es", "de", "it", "nl", "pt", "ru", "ko",
        "ch", "zh", "fi", "sv", "da", "no", "pl", "pt-br", "en-gb", "tr",
    )

    /** SceSystemParamLang of [locale], or -1 when the Vita has no such language. */
    fun of(locale: Locale): Int = when (locale.language.lowercase(Locale.ROOT)) {
        "ja" -> 0
        "en" -> if (locale.country == "GB") 18 else 1
        "fr" -> 2
        "es" -> 3
        "de" -> 4
        "it" -> 5
        "nl" -> 6
        "pt" -> if (locale.country == "BR") 17 else 7
        "ru" -> 8
        "ko" -> 9
        "zh" -> if (locale.country in setOf("TW", "HK", "MO") || locale.script == "Hant") 10 else 11
        "fi" -> 12
        "sv" -> 13
        "da" -> 14
        "nb", "nn", "no" -> 15
        "pl" -> 16
        "tr" -> 19
        else -> -1
    }

    fun isVitaLanguage(locale: Locale): Boolean = of(locale) >= 0

    /** The system language for a UI language: itself when the Vita has it, else English. */
    fun forLocale(locale: Locale): Int = of(locale).takeIf { it >= 0 } ?: ENGLISH

    /**
     * Settings > Language > System Language: the host's one stored value (also the language games
     * get), set before the shell loads titles; null until then.
     */
    @Volatile var system: Int? = null

    /** The system language: [system] when the host set it, else the one for the current UI language. */
    fun current(): Int = system?.takeIf { it in LIVEAREA_CODES.indices } ?: forLocale(Locale.getDefault())

    fun liveAreaCode(language: Int): String = LIVEAREA_CODES.getOrElse(language) { "en" }

    /** param.sfo key of the localized [key] (TITLE, STITLE) for [language]: TITLE_01, ... */
    fun sfoKey(key: String, language: Int): String = "%s_%02d".format(Locale.ROOT, key, language)
}
