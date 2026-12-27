// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common.helppreview

import android.content.Context
import android.content.res.Configuration
import java.io.File
import java.util.Locale
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

/**
 * Every option of the app explains itself: a text in every language and a live picture under it. The texts are
 * collected from the sources, so an option added later without a picture or a translation fails here.
 */
@RunWith(RobolectricTestRunner::class)
@Config(manifest = Config.NONE, sdk = [35])
class HelpCoverageTest {
    private val context: Context get() = RuntimeEnvironment.getApplication()

    @Test fun everyHelpTextHasAPictureInEveryLanguage() {
        val used = helpTextsInUse()
        assertTrue("only ${used.size} help texts found: the search in the sources is broken", used.size > 90)
        // The languages are really switched: otherwise every one of them would pass as English.
        assertEquals(LANGUAGES.size, LANGUAGES.map { localized(it).getString(key("settings_help_screen_filter")) }.distinct().size)
        val missing = LANGUAGES.flatMap { tag ->
            val localized = localized(tag)
            used.filter { findHelpPreview(context, localized, it) == null }.map { "$tag $it" }
        }
        assertEquals("help texts without a live picture", emptyList<String>(), missing)
    }

    @Test fun everyOptionRowHasAPictureInEveryLanguage() {
        val rows = optionRows()
        assertTrue("only ${rows.size} rows found: the search in the sources is broken", rows.size > 150)
        val missing = LANGUAGES.flatMap { tag ->
            val localized = localized(tag)
            rows.filter { (_, texts) -> texts.none { findHelpPreview(context, localized, it) != null } }.map { (place, texts) -> "$tag $place $texts" }
        }
        assertEquals("options without a live picture", emptyList<String>(), missing)
    }

    @Test fun everyHelpTextIsTranslated() {
        val aliases = Regex("""<string name="(\w+)"[^>]*>@string/(\w+)</string>""").findAll(strings("values")).associate { it.groupValues[1] to it.groupValues[2] }
        val english = texts("values")
        val problems = LANGUAGES.filter { it != "en" }.flatMap { tag ->
            val own = texts("values-$tag")
            helpTextsInUse().map { aliases[it] ?: it }.distinct().mapNotNull { key ->
                when {
                    own[key].isNullOrBlank() -> "$tag $key is missing"
                    own[key] == english[key] -> "$tag $key is still English"
                    else -> null
                }
            }
        }
        assertEquals(emptyList<String>(), problems)
    }

    @Test fun thePictureIsFoundUnderASummaryToo() {
        // The help itself has a blank line in it: the last paragraph alone is not the text the picture is filed under.
        val help = context.getString(key("settings_help_screen_filter"))
        assertTrue(help.contains("\n\n"))
        assertNotNull(findHelpPreview(context, help))
        assertNotNull(findHelpPreview(context, "Summary\n\n$help"))
        assertEquals(null, findHelpPreview(context, "A cheat without a text"))
    }

    @Test fun thePicturesOfTheTranslationsAreFoundInEveryLanguage() {
        LANGUAGES.forEach { tag ->
            val localized = localized(tag)
            assertNotNull(tag, findHelpPreview(localized, localized.getString(key("translations_hint"))))
            // the names of the buttons stand in the text
            val names = arrayOf("translations_page", "translations_from_file", "translations_install").map { localized.getString(key(it)) }
            assertNotNull(tag, findHelpPreview(localized, localized.getString(key("translations_steps"), *names.toTypedArray())))
        }
    }

    private fun findHelpPreview(app: Context, localized: Context, name: String): HelpPreviewSpec? =
        findHelpPreview(localized, localized.getString(localized.resources.getIdentifier(name, "string", app.packageName)))

    private fun key(name: String) = context.resources.getIdentifier(name, "string", context.packageName).also { assertTrue(name, it != 0) }

    private fun localized(tag: String): Context =
        context.createConfigurationContext(Configuration(context.resources.configuration).apply { setLocale(Locale.forLanguageTag(tag)) })

    /** The names of the help texts the screens use. */
    private fun helpTextsInUse(): List<String> {
        val ui = File("src/main/java/com/sbro/emucorev/ui")
        assertTrue(ui.absolutePath, ui.isDirectory)
        val named = Regex("""R\.string\.(\w*help\w*)""")
        return ui.walkTopDown().filter { it.extension == "kt" && "helppreview" !in it.path }
            .flatMap { file -> named.findAll(file.readText()).map { it.groupValues[1] } }
            .filter { it !in NOT_AN_OPTION }.distinct().sorted().toList()
    }

    /** Every call of a settings row in the sources: where it stands and the texts it names. Calls that pass texts on are left out. */
    private fun optionRows(): List<Pair<String, List<String>>> {
        val call = Regex("""\b(${ROWS.joinToString("|")})\(""")
        val name = Regex("""R\.string\.(\w+)""")
        return File("src/main/java/com/sbro/emucorev/ui").walkTopDown().filter { it.extension == "kt" && "helppreview" !in it.path }.flatMap { file ->
            val text = file.readText()
            call.findAll(text).filter { !text.substring(0, it.range.first).endsWith("fun ") }.mapNotNull { match ->
                var depth = 1
                var end = match.range.last + 1
                while (end < text.length && depth > 0) { if (text[end] == '(') depth++ else if (text[end] == ')') depth--; end++ }
                val texts = name.findAll(text.substring(match.range.last, end)).map { it.groupValues[1] }.toList()
                val line = text.substring(0, match.range.first).count { it == '\n' } + 1
                if (texts.isEmpty() || texts.any { it in NOT_AN_OPTION }) null else "${file.name}:$line ${match.groupValues[1]}" to texts
            }.toList()
        }.toList()
    }

    private fun strings(folder: String) = File("src/main/res/$folder/strings.xml").readText()

    private fun texts(folder: String): Map<String, String> =
        Regex("""<string name="(\w+)"[^>]*>(.*?)</string>""", RegexOption.DOT_MATCHES_ALL).findAll(strings(folder)).associate { it.groupValues[1] to it.groupValues[2] }

    private companion object {
        val LANGUAGES = listOf("en", "ar", "cs", "de", "es", "fa", "fr", "hi", "in", "it", "ja", "ko", "pl", "pt", "ru", "tr", "uk", "zh")

        /** The rows an option is made of. Rows that only do something (open a page, reset) tell it in their second line. */
        val ROWS = listOf(
            "Toggle", "ToggleRow", "SliderRow", "SettingToggleRow", "SettingChoiceRow", "SettingSliderRow", "GameManagerToggleRow", "StatsScreenChoiceRow",
            "StatsSlider", "MenuToggleRow", "MenuSliderRow", "MenuChipRow", "KeyboardMouseToggleRow", "KeyboardMouseChoiceSection", "KeyboardMouseSliderItem",
            "DiscordToggleRow", "DriveToggle", "VibrationTestRow", "TitleWithHelp", "SettingHelpButton"
        )

        /** Parts of the help dialog itself, a search field, and the switch of a whole group of cheats. */
        val NOT_AN_OPTION = setOf(
            "settings_help_content_description", "settings_help_dialog_eyebrow", "settings_help_reset_tip_title", "settings_help_reset_tip_body",
            "profile_leaderboard_search_help", "emulation_cheats_group_enable"
        )
    }
}
