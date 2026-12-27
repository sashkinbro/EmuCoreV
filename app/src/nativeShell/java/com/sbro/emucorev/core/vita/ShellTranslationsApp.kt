// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.vita

import android.app.Application
import android.net.Uri
import com.sbro.emucorev.R
import com.sbro.emucorev.core.translations.CatalogTranslation
import com.sbro.emucorev.core.translations.InstalledTranslation
import com.sbro.emucorev.core.translations.TranslationCatalog
import com.sbro.emucorev.data.InstalledVitaGame
import com.sbro.emucorev.nativeui.shell.NativeShellActivity
import com.sbro.emucorev.nativeui.shell.HELP_ROW_BASE
import com.sbro.emucorev.nativeui.shell.ShellAppHost
import com.sbro.emucorev.nativeui.shell.ShellPage
import com.sbro.emucorev.nativeui.shell.ShellTransition
import com.sbro.emucorev.ui.translations.TranslationManagerState
import com.sbro.emucorev.ui.translations.TranslationManagerViewModel
import com.sbro.emucorev.ui.translations.folder
import com.sbro.emucorev.ui.translations.languageName
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.launch
import java.io.File
import java.util.Locale

/** What the application needs from the shell host. */
internal interface ShellTranslationsActions {
    val locale: Locale
    fun pickFile(onPicked: (Uri?) -> Unit)
    fun pickFolder(onPicked: (Uri?) -> Unit)
    fun openPage(url: String)
}

/** Where the user is in the application. */
internal sealed interface TranslationScreen {
    data object Root : TranslationScreen
    data object Languages : TranslationScreen
    /** [language] null: everything for the games of the device. */
    data class Catalogue(val language: String?, val from: Int = 0) : TranslationScreen
    data class Entry(val id: String) : TranslationScreen
    data class Installed(val titleId: String, val id: String) : TranslationScreen
    data class Delete(val titleId: String, val id: String) : TranslationScreen
}

/** What a row does when it is pressed. */
internal sealed interface TranslationCommand {
    data class Open(val screen: TranslationScreen) : TranslationCommand
    /** A file from the device, for [game] and as [entry] of the catalogue when it was asked for there. */
    data class FromFile(val game: String? = null, val entry: CatalogTranslation? = null) : TranslationCommand
    data object FromFolder : TranslationCommand
    data class Install(val entry: CatalogTranslation, val game: String) : TranslationCommand
    data class Page(val url: String) : TranslationCommand
    data class Use(val translation: InstalledTranslation, val on: Boolean) : TranslationCommand
    data class Delete(val translation: InstalledTranslation) : TranslationCommand
    data class ChooseGame(val game: String) : TranslationCommand
    data object LoadCatalogue : TranslationCommand
}

internal class TranslationRow(val item: ListItem, val command: TranslationCommand? = null)
internal class TranslationListing(val title: String, val rows: List<TranslationRow>)

/** What every screen of the application shows; no drawing here. */
internal class TranslationListings(private val string: (Int) -> String, private val locale: Locale) {
    fun of(screen: TranslationScreen, state: TranslationManagerState): TranslationListing? = when (screen) {
        TranslationScreen.Root -> root(state)
        TranslationScreen.Languages -> languages(state)
        is TranslationScreen.Catalogue -> catalogue(screen, state)
        is TranslationScreen.Entry -> state.catalog.firstOrNull { it.id == screen.id }?.let { entry(it, state) }
        is TranslationScreen.Installed -> find(state, screen.titleId, screen.id)?.let { installed(it, state) }
        is TranslationScreen.Delete -> find(state, screen.titleId, screen.id)?.let(::delete)
    }

    fun chooseGame(state: TranslationManagerState) = TranslationListing(string(R.string.translations_choose_game), state.games.map { game ->
        TranslationRow(ListItem(game.title, detail = game.titleId, icon = icon(game)), TranslationCommand.ChooseGame(game.folder))
    })

    private fun root(state: TranslationManagerState): TranslationListing {
        val steps = string(R.string.translations_steps)
            .format(string(R.string.translations_page), string(R.string.translations_from_file), string(R.string.translations_install))
        val mine = TranslationManagerViewModel.visible(state.catalog, state.games, "", null, onlyMine = true).size
        val rows = mutableListOf(
            open(string(R.string.translations_my_games), TranslationScreen.Catalogue(null), mine),
            open(string(R.string.translations_catalog), TranslationScreen.Languages, state.catalog.size, steps),
            TranslationRow(ListItem(string(R.string.translations_from_file), help = string(R.string.translations_hint)), TranslationCommand.FromFile()),
            TranslationRow(ListItem(string(R.string.translations_from_folder)), TranslationCommand.FromFolder)
        )
        val here = state.installed.values.flatten()
        rows += text(string(if (here.isEmpty()) R.string.translations_none else R.string.translations_installed))
        here.sortedBy { titleOf(state, it.titleId).lowercase(locale) }.forEach { translation ->
            rows += TranslationRow(
                ListItem(
                    titleOf(state, translation.titleId), detail = nameOf(translation), icon = gameOf(state, translation.titleId)?.let(::icon),
                    value = string(if (translation.active) R.string.help_preview_on else R.string.help_preview_off)
                ),
                TranslationCommand.Open(TranslationScreen.Installed(translation.titleId, translation.id))
            )
        }
        return TranslationListing(string(R.string.translations_title), rows)
    }

    private fun languages(state: TranslationManagerState): TranslationListing {
        val rows = state.catalog.groupingBy { it.language.lowercase() }.eachCount().entries
            .sortedWith(compareBy({ Locale.forLanguageTag(it.key).language != locale.language }, { -it.value }))
            .map { open(languageName(it.key, locale), TranslationScreen.Catalogue(it.key), it.value) }
        return TranslationListing(string(R.string.translations_catalog), rows.ifEmpty { missing(state) })
    }

    private fun catalogue(screen: TranslationScreen.Catalogue, state: TranslationManagerState): TranslationListing {
        val all = TranslationManagerViewModel.visible(state.catalog, state.games, "", screen.language, onlyMine = screen.language == null)
        val rows = all.drop(screen.from).take(PAGE).map { entry ->
            val game = gameFor(state, entry)
            val about = listOfNotNull(
                languageName(entry.language, locale).takeIf { screen.language == null },
                entry.version.takeIf(String::isNotBlank), entry.authors.takeIf(String::isNotBlank)
            ).joinToString(" · ")
            TranslationRow(
                ListItem(
                    entry.game, detail = about.ifBlank { entry.titles.joinToString { it.id } }, icon = game?.let(::icon),
                    value = string(R.string.translations_is_installed).takeIf { game != null && installedFrom(state, game, entry) != null }
                ),
                TranslationCommand.Open(TranslationScreen.Entry(entry.id))
            )
        }.toMutableList()
        if (all.size > screen.from + PAGE) rows += open(string(R.string.common_next), screen.copy(from = screen.from + PAGE), all.size - screen.from - PAGE)
        val title = string(if (screen.language == null) R.string.translations_my_games else R.string.translations_catalog)
        return TranslationListing(screen.language?.let { languageName(it, locale) } ?: title, rows.ifEmpty { missing(state) })
    }

    private fun entry(entry: CatalogTranslation, state: TranslationManagerState): TranslationListing {
        val game = gameFor(state, entry)
        val needed = game?.let { entry.titleFor(it.folder)?.version }.orEmpty()
        val own = game?.version.orEmpty()
        val about = listOfNotNull(
            listOf(languageName(entry.language, locale), entry.version).filter(String::isNotBlank).joinToString(" · "),
            entry.content.mapNotNull(::content).joinToString().takeIf(String::isNotBlank),
            entry.authors.takeIf(String::isNotBlank)?.let { string(R.string.translations_authors).format(it) },
            entry.titles.joinToString { listOf(it.id, it.version).filter(String::isNotBlank).joinToString(" ") }.takeIf(String::isNotBlank),
            string(R.string.translations_other_version).format(needed, own)
                .takeIf { needed.isNotBlank() && own.isNotBlank() && !TranslationCatalog.sameVersion(needed, own) },
            entry.note(locale).takeIf(String::isNotBlank)
        ).joinToString("\n")
        val rows = mutableListOf(text(about))
        if (game != null && entry.file != null) rows += TranslationRow(ListItem(string(R.string.translations_install)), TranslationCommand.Install(entry, game.folder))
        if (entry.page.isNotBlank()) rows += TranslationRow(ListItem(string(R.string.translations_page)), TranslationCommand.Page(entry.page))
        if (game != null && entry.file == null) rows += TranslationRow(ListItem(string(R.string.translations_from_file)), TranslationCommand.FromFile(game.folder, entry))
        return TranslationListing(entry.game, rows)
    }

    private fun installed(translation: InstalledTranslation, state: TranslationManagerState): TranslationListing {
        val about = listOf(translation.version, translation.authors, translation.titleId).filter(String::isNotBlank).joinToString(" · ")
        val rows = mutableListOf(
            text(about),
            TranslationRow(ListItem(nameOf(translation), arrow = false, check = translation.active), TranslationCommand.Use(translation, !translation.active))
        )
        TranslationManagerViewModel.hasUpdate(translation, state.catalog)?.let { newer ->
            rows += TranslationRow(ListItem(string(R.string.translations_update), value = newer.version), TranslationCommand.Open(TranslationScreen.Entry(newer.id)))
        }
        if (TranslationCatalog.isSecure(translation.page)) rows += TranslationRow(ListItem(string(R.string.translations_page)), TranslationCommand.Page(translation.page))
        rows += TranslationRow(ListItem(string(R.string.translations_delete)), TranslationCommand.Open(TranslationScreen.Delete(translation.titleId, translation.id)))
        return TranslationListing(titleOf(state, translation.titleId), rows)
    }

    private fun delete(translation: InstalledTranslation) = TranslationListing(
        string(R.string.translations_delete),
        listOf(
            text(string(R.string.translations_delete_confirm).format(nameOf(translation))),
            TranslationRow(ListItem(string(R.string.translations_delete), arrow = false), TranslationCommand.Delete(translation))
        )
    )

    private fun missing(state: TranslationManagerState): List<TranslationRow> = when {
        state.catalog.isNotEmpty() || (!state.catalogLoading && !state.catalogFailed) -> listOf(text(string(R.string.translations_nothing_found)))
        state.catalogFailed -> listOf(
            text(string(R.string.translations_catalog_failed)),
            TranslationRow(ListItem(string(R.string.cheat_catalog_retry), arrow = false), TranslationCommand.LoadCatalogue)
        )
        else -> listOf(text("…"))
    }

    private fun open(label: String, screen: TranslationScreen, count: Int, help: String? = null) =
        TranslationRow(ListItem(label, value = "$count".takeIf { count > 0 }, help = help), TranslationCommand.Open(screen))

    private fun text(value: String) = TranslationRow(ListItem(value, text = true))

    private fun nameOf(translation: InstalledTranslation): String = when {
        translation.byHand -> string(R.string.translations_by_hand)
        translation.language.isNotBlank() -> languageName(translation.language, locale)
        else -> translation.name.ifBlank { translation.id }
    }

    private fun content(part: String): String? = when (part) {
        "text" -> string(R.string.translations_part_text)
        "images" -> string(R.string.translations_part_images)
        "voice" -> string(R.string.translations_part_voice)
        "partial" -> string(R.string.translations_part_partial)
        else -> null
    }

    private fun gameFor(state: TranslationManagerState, entry: CatalogTranslation) = state.games.firstOrNull { entry.titleFor(it.folder) != null }
    private fun gameOf(state: TranslationManagerState, titleId: String) = state.games.firstOrNull { it.folder.equals(titleId, ignoreCase = true) }
    private fun titleOf(state: TranslationManagerState, titleId: String) = gameOf(state, titleId)?.title ?: titleId
    private fun icon(game: InstalledVitaGame) = game.iconPath?.let(::File)
    private fun find(state: TranslationManagerState, titleId: String, id: String) =
        state.installed[titleId]?.firstOrNull { it.id == id }
    private fun installedFrom(state: TranslationManagerState, game: InstalledVitaGame, entry: CatalogTranslation) =
        state.installed.entries.firstOrNull { it.key.equals(game.folder, ignoreCase = true) }?.value?.firstOrNull { it.catalogId == entry.id }

    companion object {
        /** Rows are pictures: a language with hundreds of translations comes in parts. */
        const val PAGE = 40
    }
}

/**
 * Translations: an EmuCoreV addition (the console has a plugin for them), laid out as a Vita system application
 * ([ListShellApp]). The work is done by the manager of the regular library ([TranslationManagerViewModel]).
 */
internal class ShellTranslationsApp(
    private val application: Application,
    private val actions: ShellTranslationsActions,
) : ListShellApp(NativeShellActivity.TRANSLATIONS_TITLE_ID, BACKGROUND) {
    private val engine get() = engine(application)
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    @Volatile private var host: ShellAppHost? = null
    @Volatile private var visible = false
    private var watching = false
    /** The screens under each other, and the row that led on from each. */
    private val screens = ArrayDeque<TranslationScreen>()
    private val rowOf = ArrayDeque<Int>()
    private var shown: List<TranslationRow> = emptyList()
    private var drawn: Any? = null

    override fun open(host: ShellAppHost) = start(host, ShellTransition.OPEN)

    override fun restore(host: ShellAppHost, state: String) = start(host, ShellTransition.RESTORE)

    @Synchronized
    private fun start(host: ShellAppHost, transition: ShellTransition) {
        this.host = host
        visible = true
        screens.clear(); screens.addLast(TranslationScreen.Root)
        rowOf.clear(); rowOf.addLast(-1)
        engine.refresh()
        render(transition)
        watch()
    }

    override fun onReturn(host: ShellAppHost) {
        this.host = host
        if (visible) engine.refresh()
    }

    @Synchronized
    override fun onRow(host: ShellAppHost, key: Int, row: Int) {
        if (key == RESULT) return engine.messageShown()
        if (row <= HELP_ROW_BASE) {
            shown.getOrNull(HELP_ROW_BASE - row)?.item?.let { item -> item.help?.let { host.help(item.label, it) } }
            return
        }
        val command = shown.getOrNull(row)?.command ?: return
        rowOf[rowOf.lastIndex] = row
        when (command) {
            is TranslationCommand.Open -> {
                screens.addLast(command.screen)
                rowOf.addLast(-1)
                render(ShellTransition.PUSH)
            }
            is TranslationCommand.FromFile -> actions.pickFile { uri -> if (uri != null) engine.installArchive(uri, command.game, command.entry) }
            TranslationCommand.FromFolder -> actions.pickFolder { uri -> if (uri != null) engine.installFolder(uri, null) }
            is TranslationCommand.Install -> engine.installFromCatalog(command.entry, command.game)
            is TranslationCommand.Page -> actions.openPage(command.url)
            is TranslationCommand.Use -> engine.use(command.translation, command.on)
            is TranslationCommand.Delete -> engine.delete(command.translation)
            is TranslationCommand.ChooseGame -> engine.chooseGame(command.game)
            TranslationCommand.LoadCatalogue -> engine.loadCatalog()
        }
    }

    @Synchronized
    override fun onBack(host: ShellAppHost, key: Int) {
        when {
            key == PROGRESS -> Unit
            key == RESULT -> engine.messageShown()
            key == CHOICE -> engine.chooseGame(null)
            screens.size > 1 -> {
                screens.removeLast()
                rowOf.removeLast()
                render(ShellTransition.POP)
            }
            else -> { visible = false; host.close() }
        }
    }

    @Synchronized
    private fun watch() {
        if (watching) return
        watching = true
        scope.launch {
            engine.state.collectLatest { state ->
                render(ShellTransition.REPLACE)
                if (state.busy != null) delay(PROGRESS_INTERVAL_MS)
            }
        }
    }

    @Synchronized
    private fun render(transition: ShellTransition) {
        val host = host ?: return
        if (!visible) return
        val state = engine.state.value
        val message = state.messages.firstOrNull()
        val listings = TranslationListings(host::string, actions.locale)
        var step = transition
        val view = when {
            message != null -> {
                val value = message.argument?.let { host.string(message.text).format(it) } ?: host.string(message.text)
                View(value) { dialogPage(host, RESULT, value, null, button = true) }
            }
            state.askGame -> listings.chooseGame(state).let { listing ->
                View(CHOICE, listing.rows) { listPage(host, CHOICE, listing.title, listing.rows.map { it.item }) }
            }
            state.busy != null -> View(state.busy to state.progress) {
                dialogPage(host, PROGRESS, host.string(R.string.translations_add), state.progress ?: 0f, button = false)
            }
            else -> {
                // what was shown is gone, as after deleting it: back to what is there
                var listing = listings.of(screens.last(), state)
                var gone = 0
                while (listing == null) {
                    screens.removeLast()
                    rowOf.removeLast()
                    gone++
                    listing = listings.of(screens.last(), state)
                }
                // the shell keeps its own stack of pages: one page back, or the first page alone
                if (gone > 0) step = if (screens.size == 1) ShellTransition.RESTORE else ShellTransition.POP
                val content = listing.rows.map { row -> row.item.run { listOf(label, value, detail, check) } }
                View(screens.last() to content, listing.rows) {
                    listPage(host, screens.size - 1, listing.title, listing.rows.map { it.item }, rowOf.last())
                }
            }
        }
        shown = view.rows
        // the manager tells about more than is on the screen; the same page is not drawn again
        if (step == ShellTransition.REPLACE && view.content == drawn) return
        drawn = view.content
        host.show(view.draw(), step)
    }

    /** What is to be shown; [content] tells whether it is what the screen has already. */
    private class View(val content: Any, val rows: List<TranslationRow> = emptyList(), val draw: () -> ShellPage)

    companion object {
        /** Pages of the list are numbered by their depth. */
        private const val PROGRESS = 100
        private const val RESULT = 101
        private const val CHOICE = 102
        private const val PROGRESS_INTERVAL_MS = 120L
        const val BACKGROUND = 0x45c50003

        // One manager per process: an installation goes on when the shell Activity is recreated.
        @Volatile private var shared: TranslationManagerViewModel? = null
        @Synchronized private fun engine(application: Application): TranslationManagerViewModel =
            shared ?: TranslationManagerViewModel(application).also { shared = it }
    }
}
