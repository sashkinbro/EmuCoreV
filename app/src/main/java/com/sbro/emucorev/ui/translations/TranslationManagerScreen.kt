// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.translations

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsIgnoringVisibility
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.items
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.DeleteOutline
import androidx.compose.material.icons.rounded.Download
import androidx.compose.material.icons.rounded.FolderOpen
import androidx.compose.material.icons.rounded.Language
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material.icons.rounded.Search
import androidx.compose.material.icons.rounded.Translate
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalUriHandler
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.lifecycle.viewmodel.compose.viewModel
import com.sbro.emucorev.R
import com.sbro.emucorev.core.formatSaveStateSize
import com.sbro.emucorev.core.translations.CatalogTranslation
import com.sbro.emucorev.core.translations.InstalledTranslation
import com.sbro.emucorev.core.translations.TranslationCatalog
import com.sbro.emucorev.data.InstalledVitaGame
import com.sbro.emucorev.tv.TvPageStart
import com.sbro.emucorev.ui.common.AppAlertDialog
import com.sbro.emucorev.ui.common.DestructiveConfirmDialog
import com.sbro.emucorev.ui.common.FadingLazyColumn
import com.sbro.emucorev.ui.common.FadingLazyRow
import com.sbro.emucorev.ui.common.GameCoverArt
import com.sbro.emucorev.ui.common.ScreenTopBar
import com.sbro.emucorev.ui.common.TitleWithHelp
import com.sbro.emucorev.ui.common.controllerFocus
import com.sbro.emucorev.ui.common.premiumFilterChipColors
import com.sbro.emucorev.ui.common.safeLaunch
import com.sbro.emucorev.ui.common.showNoDocumentPickerMessage
import com.sbro.emucorev.ui.theme.ScreenContentBottomPadding
import com.sbro.emucorev.ui.theme.ScreenHorizontalPadding
import com.sbro.emucorev.ui.theme.neon.neonButtonShape
import com.sbro.emucorev.ui.theme.neon.neonChipShape
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.style.CircularProgressIndicator
import com.sbro.emucorev.ui.theme.style.FilledTonalButton
import com.sbro.emucorev.ui.theme.style.FilterChip
import com.sbro.emucorev.ui.theme.style.IconButton
import com.sbro.emucorev.ui.theme.style.LinearProgressIndicator
import com.sbro.emucorev.ui.theme.style.OutlinedButton
import com.sbro.emucorev.ui.theme.style.Surface
import com.sbro.emucorev.ui.theme.style.Switch
import com.sbro.emucorev.ui.theme.style.TextButton
import java.util.Locale

/** Translations of all games, or of the one with [titleId] when it was opened from its menu. */
@Composable
fun TranslationManagerScreen(
    titleId: String?,
    onBackClick: () -> Unit,
    onMenuClick: (() -> Unit)? = null,
    viewModel: TranslationManagerViewModel = viewModel()
) {
    val state by viewModel.state.collectAsState()
    val context = LocalContext.current
    val links = LocalUriHandler.current
    val locale = LocalConfiguration.current.locales[0]
    var query by rememberSaveable { mutableStateOf("") }
    var language by rememberSaveable { mutableStateOf<String?>(null) }
    var onlyMine by rememberSaveable { mutableStateOf(false) }
    var deleting by remember { mutableStateOf<InstalledTranslation?>(null) }
    // a file picked for an entry of the catalogue carries its language and authors
    var pickedFor by remember { mutableStateOf<Pair<String, CatalogTranslation>?>(null) }

    val game = remember(state.games, titleId) { titleId?.let { id -> state.games.firstOrNull { it.titleId.equals(id, true) || it.folder.equals(id, true) } } }
    val games = remember(state.games, game) { game?.let(::listOf) ?: state.games }
    val busy = state.busy != null

    val filePicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        val target = pickedFor
        pickedFor = null
        if (uri != null) viewModel.installArchive(uri, target?.first ?: game?.folder, target?.second)
    }
    val folderPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
        if (uri != null) viewModel.installFolder(uri, game?.folder)
    }
    fun pickFile(target: Pair<String, CatalogTranslation>?) {
        pickedFor = target
        filePicker.safeLaunch(arrayOf("*/*")) { context.showNoDocumentPickerMessage() }
    }

    val installed = remember(state.installed, state.games, game) {
        val titles = state.games.associate { it.folder.uppercase() to it.title }
        state.installed.filterKeys { game == null || it.equals(game.folder, ignoreCase = true) }
            .map { (id, list) -> Triple(id, titles[id.uppercase()] ?: id, list) }.sortedBy { it.second.lowercase() }
    }
    val offered = remember(state.catalog, games, game) {
        if (game == null) state.catalog else state.catalog.filter { it.titleFor(game.folder) != null }
    }
    val languages = remember(offered, locale) {
        offered.groupingBy { it.language.lowercase() }.eachCount().entries
            .sortedWith(compareBy({ Locale.forLanguageTag(it.key).language != locale.language }, { -it.value })).map { it.key }
    }
    val chosenLanguage = language?.takeIf { it in languages }
    val visible = remember(offered, games, query, chosenLanguage, onlyMine) {
        TranslationManagerViewModel.visible(offered, games, query, chosenLanguage, onlyMine && game == null)
    }

    val startFocus = remember { FocusRequester() }
    TvPageStart(loading = state.loading) { startFocus.requestFocus() }

    FadingLazyColumn(
        modifier = Modifier.fillMaxSize().background(MaterialTheme.colorScheme.background).navigationBarsPadding(),
        contentPadding = PaddingValues(
            start = ScreenHorizontalPadding,
            end = ScreenHorizontalPadding,
            top = WindowInsets.statusBarsIgnoringVisibility.asPaddingValues().calculateTopPadding(),
            bottom = ScreenContentBottomPadding
        ),
        verticalArrangement = Arrangement.spacedBy(12.dp)
    ) {
        item(key = "top") {
            ScreenTopBar(
                title = stringResource(R.string.translations_title),
                subtitle = game?.let { "${it.title} · ${it.titleId}" },
                onBackClick = onBackClick,
                onMenuClick = onMenuClick,
                actions = {
                    IconButton(onClick = viewModel::refresh, enabled = !busy) {
                        Icon(Icons.Rounded.Refresh, stringResource(R.string.library_refresh), tint = MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                }
            )
        }

        item(key = "add") {
            TranslationCard {
                CardTitle(stringResource(R.string.translations_add), help = stringResource(R.string.translations_hint))
                CardText(stringResource(R.string.translations_add_hint))
                if (state.busy == "") Working(null) else Actions {
                    Action(Icons.Rounded.Translate, stringResource(R.string.translations_from_file), !busy, main = true, Modifier.focusRequester(startFocus)) { pickFile(null) }
                    Action(Icons.Rounded.FolderOpen, stringResource(R.string.translations_from_folder), !busy) {
                        folderPicker.safeLaunch(null) { context.showNoDocumentPickerMessage() }
                    }
                }
            }
        }

        item(key = "installed") { SectionTitle(stringResource(R.string.translations_installed), installed.sumOf { it.third.size }) }
        if (installed.isEmpty() && !state.loading) item(key = "none") { CardText(stringResource(R.string.translations_none)) }
        items(installed, key = { "game-${it.first}" }) { (_, title, list) ->
            TranslationCard {
                if (game == null) CardTitle(title)
                list.forEach { translation ->
                    val update = TranslationManagerViewModel.hasUpdate(translation, state.catalog)
                    InstalledRow(
                        translation = translation,
                        locale = locale,
                        enabled = !busy,
                        working = state.busy == translation.id && translation.id.isNotEmpty(),
                        progress = state.progress,
                        onUse = { viewModel.use(translation, it) },
                        onPage = translation.page.takeIf(TranslationCatalog::isSecure)?.let { page -> { links.openUri(page) } },
                        onUpdate = update?.let { entry ->
                            { if (entry.file != null) viewModel.installFromCatalog(entry, translation.titleId) else links.openUri(entry.page) }
                        },
                        onDelete = { deleting = translation }
                    )
                }
            }
        }

        item(key = "catalog") {
            SectionTitle(
                stringResource(R.string.translations_catalog), visible.size,
                help = stringResource(R.string.translations_steps, stringResource(R.string.translations_page), stringResource(R.string.translations_from_file), stringResource(R.string.translations_install)),
                helpTitle = stringResource(R.string.translations_add)
            )
        }
        if (offered.isNotEmpty()) {
            if (game == null) item(key = "search") {
                OutlinedTextField(
                    value = query,
                    onValueChange = { query = it },
                    modifier = Modifier.fillMaxWidth(),
                    placeholder = { Text(stringResource(R.string.translations_search)) },
                    leadingIcon = { Icon(Icons.Rounded.Search, contentDescription = null) },
                    trailingIcon = if (query.isEmpty()) null else {
                        { IconButton(onClick = { query = "" }) { Icon(Icons.Rounded.Close, stringResource(R.string.common_close)) } }
                    },
                    singleLine = true,
                    shape = neonShape(18.dp)
                )
            }
            item(key = "filters") {
                Filters(
                    languages = languages,
                    chosen = chosenLanguage,
                    onLanguage = { language = it },
                    onlyMine = onlyMine.takeIf { game == null },
                    onOnlyMine = { onlyMine = it }
                )
            }
        }
        when {
            state.catalogLoading && state.catalog.isEmpty() -> item(key = "loading") {
                Box(Modifier.fillMaxWidth().padding(20.dp), contentAlignment = Alignment.Center) { CircularProgressIndicator(Modifier.size(28.dp)) }
            }
            state.catalogFailed && state.catalog.isEmpty() -> item(key = "failed") {
                TranslationCard {
                    CardText(stringResource(R.string.translations_catalog_failed))
                    TextButton(onClick = viewModel::loadCatalog) { Text(stringResource(R.string.cheat_catalog_retry)) }
                }
            }
            visible.isEmpty() -> item(key = "nothing") { CardText(stringResource(R.string.translations_nothing_found)) }
        }
        items(visible, key = { "entry-${it.id}" }) { entry ->
            val mine = games.filter { entry.titleFor(it.folder) != null }
            val target = mine.firstOrNull()
            val present = target?.let { own -> state.installed.entries.firstOrNull { it.key.equals(own.folder, true) } }?.value.orEmpty()
                .firstOrNull { it.catalogId == entry.id }
            CatalogCard(
                entry = entry,
                game = target,
                installed = present != null,
                locale = locale,
                enabled = !busy,
                working = state.busy == entry.id,
                progress = state.progress,
                onInstall = if (target == null || entry.file == null) null else { { viewModel.installFromCatalog(entry, target.folder) } },
                onPage = entry.page.takeIf(String::isNotEmpty)?.let { page -> { links.openUri(page) } },
                onFromFile = if (target == null || entry.file != null) null else { { pickFile(target.folder to entry) } }
            )
        }
    }

    deleting?.let { translation ->
        DestructiveConfirmDialog(
            title = stringResource(R.string.translations_delete),
            message = stringResource(R.string.translations_delete_confirm, nameOf(translation, locale)),
            confirmLabel = stringResource(R.string.translations_delete),
            onConfirm = {
                deleting = null
                viewModel.delete(translation)
            },
            onDismissRequest = { deleting = null },
            icon = Icons.Rounded.DeleteOutline
        )
    }
    if (state.askGame) ChooseGameDialog(state.games, onChoose = { viewModel.chooseGame(it.folder) }, onDismiss = { viewModel.chooseGame(null) })
    state.messages.firstOrNull()?.let { message ->
        AppAlertDialog(
            onDismissRequest = viewModel::messageShown,
            icon = { Icon(Icons.Rounded.Translate, contentDescription = null) },
            title = { Text(stringResource(R.string.translations_title)) },
            text = { Text(message.argument?.let { stringResource(message.text, it) } ?: stringResource(message.text)) },
            confirmButton = { TextButton(onClick = viewModel::messageShown) { Text(stringResource(R.string.common_close)) } }
        )
    }
}

@Composable
private fun InstalledRow(
    translation: InstalledTranslation,
    locale: Locale,
    enabled: Boolean,
    working: Boolean,
    progress: Float?,
    onUse: (Boolean) -> Unit,
    onPage: (() -> Unit)?,
    onUpdate: (() -> Unit)?,
    onDelete: () -> Unit
) {
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            Column(Modifier.weight(1f)) {
                Text(nameOf(translation, locale), style = MaterialTheme.typography.bodyLarge, fontWeight = FontWeight.Medium)
                CardText(
                    listOfNotNull(
                        translation.version.takeIf(String::isNotBlank),
                        translation.authors.takeIf(String::isNotBlank),
                        formatSaveStateSize(translation.bytes)
                    ).joinToString(" · ")
                )
            }
            Switch(checked = translation.active, enabled = enabled, onCheckedChange = onUse)
        }
        if (working) Working(progress) else Actions {
            if (onUpdate != null) Action(Icons.Rounded.Download, stringResource(R.string.translations_update), enabled, main = true, onClick = onUpdate)
            if (onPage != null) Action(Icons.Rounded.Language, stringResource(R.string.translations_page), true, onClick = onPage)
            Action(Icons.Rounded.DeleteOutline, stringResource(R.string.translations_delete), enabled, onClick = onDelete)
        }
    }
}

@Composable
private fun CatalogCard(
    entry: CatalogTranslation,
    game: InstalledVitaGame?,
    installed: Boolean,
    locale: Locale,
    enabled: Boolean,
    working: Boolean,
    progress: Float?,
    onInstall: (() -> Unit)?,
    onPage: (() -> Unit)?,
    onFromFile: (() -> Unit)?
) {
    TranslationCard {
        Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            if (game != null) Cover(game, 48.dp)
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(3.dp)) {
                CardTitle(entry.game)
                Text(
                    listOfNotNull(languageName(entry.language, locale), entry.version.takeIf(String::isNotBlank)).joinToString(" · "),
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.primary
                )
                val parts = entry.content.mapNotNull { contentLabel(it) }
                if (parts.isNotEmpty()) CardText(parts.joinToString(", "))
                if (entry.authors.isNotBlank()) CardText(stringResource(R.string.translations_authors, entry.authors))
                if (entry.titles.isNotEmpty()) CardText(entry.titles.joinToString { title -> listOf(title.id, title.version).filter(String::isNotBlank).joinToString(" ") })
            }
        }
        val needed = game?.let { entry.titleFor(it.folder)?.version }.orEmpty()
        when {
            game == null -> Unit
            needed.isNotBlank() && !game.version.isNullOrBlank() && !TranslationCatalog.sameVersion(needed, game.version) -> Text(
                stringResource(R.string.translations_other_version, needed, game.version),
                style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error
            )
            else -> Text(
                stringResource(if (installed) R.string.translations_is_installed else R.string.translations_fits),
                style = MaterialTheme.typography.bodySmall, fontWeight = FontWeight.SemiBold, color = MaterialTheme.colorScheme.primary
            )
        }
        entry.note(locale).takeIf(String::isNotBlank)?.let { CardText(it) }
        if (working) Working(progress) else Actions {
            if (onInstall != null && !installed) Action(Icons.Rounded.Download, stringResource(R.string.translations_install), enabled, main = true, onClick = onInstall)
            if (onPage != null) Action(Icons.Rounded.Language, stringResource(R.string.translations_page), true, main = onInstall == null, onClick = onPage)
            if (onFromFile != null) Action(Icons.Rounded.FolderOpen, stringResource(R.string.translations_from_file), enabled, onClick = onFromFile)
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun Filters(languages: List<String>, chosen: String?, onLanguage: (String?) -> Unit, onlyMine: Boolean?, onOnlyMine: (Boolean) -> Unit) {
    val locale = LocalConfiguration.current.locales[0]
    FadingLazyRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        if (onlyMine != null) item(key = "mine") { Chip(stringResource(R.string.translations_my_games), onlyMine) { onOnlyMine(!onlyMine) } }
        if (languages.size > 1) {
            item(key = "all") { Chip(stringResource(R.string.translations_all_languages), chosen == null) { onLanguage(null) } }
            items(languages, key = { it }) { code -> Chip(languageName(code, locale), chosen == code) { onLanguage(code.takeIf { chosen != code }) } }
        }
    }
}

@Composable
private fun Chip(text: String, selected: Boolean, onClick: () -> Unit) = FilterChip(
    selected = selected,
    onClick = onClick,
    label = { Text(text) },
    shape = neonChipShape(),
    colors = premiumFilterChipColors()
)

@Composable
private fun ChooseGameDialog(games: List<InstalledVitaGame>, onChoose: (InstalledVitaGame) -> Unit, onDismiss: () -> Unit) = AppAlertDialog(
    onDismissRequest = onDismiss,
    icon = { Icon(Icons.Rounded.Translate, contentDescription = null) },
    title = { Text(stringResource(R.string.translations_choose_game)) },
    text = {
        // the dialog itself scrolls
        Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
            games.forEach { game ->
                Surface(
                    onClick = { onChoose(game) },
                    modifier = Modifier.fillMaxWidth().controllerFocus(shape = neonShape(14.dp)),
                    shape = neonShape(14.dp),
                    color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.4f)
                ) {
                    Row(Modifier.padding(horizontal = 12.dp, vertical = 8.dp), Arrangement.spacedBy(12.dp), Alignment.CenterVertically) {
                        Cover(game, 40.dp)
                        Column(Modifier.weight(1f)) {
                            Text(game.title, style = MaterialTheme.typography.bodyLarge, maxLines = 2, overflow = TextOverflow.Ellipsis)
                            CardText(game.titleId)
                        }
                    }
                }
            }
        }
    },
    confirmButton = { TextButton(onClick = onDismiss) { Text(stringResource(R.string.cancel)) } }
)

@Composable
private fun Cover(game: InstalledVitaGame, width: Dp) = GameCoverArt(
    titleId = game.titleId, fallbackIconPath = game.iconPath, fallbackTitle = game.title, contentDescription = null, modifier = Modifier.width(width)
)

@Composable
private fun TranslationCard(content: @Composable ColumnScope.() -> Unit) = Surface(
    modifier = Modifier.fillMaxWidth(),
    shape = neonShape(20.dp),
    color = MaterialTheme.colorScheme.surface,
    border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.7f))
) { Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(12.dp), content = content) }

@Composable
private fun SectionTitle(text: String, count: Int, help: String? = null, helpTitle: String = text) = Row(Modifier.fillMaxWidth().padding(top = 6.dp), verticalAlignment = Alignment.CenterVertically) {
    TitleWithHelp(
        text, help, Modifier.weight(1f), style = MaterialTheme.typography.titleLarge, fontWeight = FontWeight.Bold,
        color = MaterialTheme.colorScheme.onBackground, helpTitle = helpTitle, resetTip = false, eyebrow = eyebrow()
    )
    if (count > 0) Text("$count", style = MaterialTheme.typography.labelLarge, color = MaterialTheme.colorScheme.onSurfaceVariant)
}

@Composable
private fun CardTitle(text: String, help: String? = null) =
    TitleWithHelp(text, help, style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.SemiBold, color = MaterialTheme.colorScheme.onSurface, resetTip = false, eyebrow = eyebrow())

/** What stands over the title of a help dialog of this screen. */
@Composable
private fun eyebrow() = stringResource(R.string.translations_title)

@Composable
private fun CardText(text: String) = Text(text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)

@Composable
private fun Working(progress: Float?) {
    if (progress == null) LinearProgressIndicator(Modifier.fillMaxWidth()) else LinearProgressIndicator({ progress }, Modifier.fillMaxWidth())
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun Actions(content: @Composable () -> Unit) =
    FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) { content() }

@Composable
private fun Action(icon: ImageVector, text: String, enabled: Boolean, main: Boolean = false, modifier: Modifier = Modifier, onClick: () -> Unit) {
    val inside: @Composable () -> Unit = {
        Icon(icon, contentDescription = null, modifier = Modifier.size(18.dp))
        Spacer(Modifier.width(8.dp))
        Text(text)
    }
    if (main) FilledTonalButton(onClick, modifier, enabled = enabled, shape = neonButtonShape()) { inside() }
    else OutlinedButton(onClick, modifier, enabled = enabled, shape = neonButtonShape()) { inside() }
}

@Composable
private fun contentLabel(part: String): String? = when (part) {
    "text" -> stringResource(R.string.translations_part_text)
    "images" -> stringResource(R.string.translations_part_images)
    "voice" -> stringResource(R.string.translations_part_voice)
    "partial" -> stringResource(R.string.translations_part_partial)
    else -> null
}

@Composable
private fun nameOf(translation: InstalledTranslation, locale: Locale): String = when {
    translation.byHand -> stringResource(R.string.translations_by_hand)
    translation.language.isNotBlank() -> languageName(translation.language, locale)
    else -> translation.name.ifBlank { translation.id }
}

/** "uk" → "українська" in the language of the app; an unknown code stays as it is. */
internal fun languageName(code: String, locale: Locale): String {
    val tag = Locale.forLanguageTag(code)
    val name = tag.getDisplayName(locale).ifBlank { code }
    // "китайська (китайська спрощена)" says the language twice
    val inside = name.substringAfter('(', "").substringBeforeLast(')')
    return (if (inside.startsWith(tag.getDisplayLanguage(locale), ignoreCase = true)) inside else name).replaceFirstChar { it.titlecase(locale) }
}
