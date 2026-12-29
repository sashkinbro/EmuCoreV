// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.settings

import androidx.compose.ui.text.TextRange
import androidx.compose.ui.text.input.TextFieldValue
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.shape.CircleShape
import com.sbro.emucorev.ui.common.premiumFilterChipColors
import com.sbro.emucorev.ui.theme.style.FilterChip
import androidx.compose.animation.core.Animatable
import androidx.compose.foundation.BorderStroke
import com.sbro.emucorev.ui.theme.neon.neonChipShape
import androidx.compose.animation.core.tween
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.relocation.BringIntoViewRequester
import androidx.compose.foundation.relocation.bringIntoViewRequester
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.Search
import androidx.compose.material.icons.rounded.SearchOff
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.Stable
import androidx.compose.runtime.compositionLocalOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.focus.FocusDirection
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.graphics.drawOutline
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.translate
import androidx.compose.ui.input.InputMode
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.platform.LocalInputModeManager
import androidx.compose.ui.platform.LocalSoftwareKeyboardController
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.R
import androidx.compose.ui.graphics.RectangleShape
import androidx.core.view.WindowInsetsCompat
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.ui.graphics.vector.ImageVector
import com.sbro.emucorev.ui.common.FadingLazyColumn
import com.sbro.emucorev.ui.common.KeepBarsHidden
import com.sbro.emucorev.ui.common.SheetBackHandler
import com.sbro.emucorev.ui.common.rememberHiddenBars
import com.sbro.emucorev.ui.theme.ScreenHorizontalPadding
import com.sbro.emucorev.ui.theme.style.TextButton
import kotlinx.coroutines.launch
import com.sbro.emucorev.ui.theme.style.themePattern
import com.sbro.emucorev.ui.common.rememberDebouncedClick
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.style.Surface
import kotlinx.coroutines.delay
import com.sbro.emucorev.ui.theme.style.IconButton
import kotlin.random.Random

/** The search of the settings: comes up from the bottom, with what was found the last times until one types. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun SettingsSearchSheet(
    query: String,
    onQueryChange: (String) -> Unit,
    hits: List<SettingsSearchHit>?,
    recent: List<SettingsSearchEntry>,
    /** The names of everything that can be found; some of them, others every time, are offered to start with. */
    names: List<String>,
    onForgetRecent: () -> Unit,
    onOpen: (SettingsSearchEntry) -> Unit,
    onDismiss: () -> Unit
) {
    // Deprecated factory kept: the replacement is not a verified drop-in for skipPartiallyExpanded = true.
    val sheet = @Suppress("DEPRECATION") rememberModalBottomSheetState(skipPartiallyExpanded = true)
    val scope = rememberCoroutineScope()
    val keyboard = LocalSoftwareKeyboardController.current
    val hiddenBars = rememberHiddenBars()
    val list = rememberLazyListState()
    LaunchedEffect(query) { list.requestScrollToItem(0) }
    val hints = remember(names.isEmpty()) { pickSearchHints(names) }
    // The option is opened under the sheet, and the sheet goes down over it.
    val open: (SettingsSearchEntry) -> Unit = { entry ->
        keyboard?.hide()
        onOpen(entry)
        scope.launch { sheet.hide() }.invokeOnCompletion { onDismiss() }
    }
    ModalBottomSheet(
        onDismissRequest = onDismiss,
        modifier = Modifier.themePattern(RectangleShape),
        sheetState = sheet,
        // Over the whole screen: cut words of the settings beside it would only be in the way.
        sheetMaxWidth = Dp.Unspecified,
        shape = RectangleShape,
        containerColor = MaterialTheme.colorScheme.background
    ) {
        KeepBarsHidden(hiddenBars or WindowInsetsCompat.Type.statusBars())
        SheetBackHandler { scope.launch { sheet.hide() }.invokeOnCompletion { onDismiss() } }
        Column(
            modifier = Modifier
                .fillMaxHeight()
                .align(Alignment.CenterHorizontally)
                .widthIn(max = 840.dp)
                .fillMaxWidth()
        ) {
            SettingsSearchField(
                query = query,
                onQueryChange = onQueryChange,
                modifier = Modifier.padding(horizontal = ScreenHorizontalPadding)
            )
            FadingLazyColumn(
                state = list,
                modifier = Modifier.fillMaxWidth().weight(1f).imePadding(),
                contentPadding = PaddingValues(top = 12.dp, bottom = 24.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                when {
                    query.isNotBlank() && hits == null -> Unit
                    query.isNotBlank() && hits!!.isEmpty() -> item(key = "empty") { SettingsSearchCard { SettingsSearchEmpty() } }
                    query.isNotBlank() -> items(hits!!, key = { it.entry.id }) { SettingsSearchResult(it, open) }
                    recent.isEmpty() -> item(key = "hint") { SettingsSearchHint(hints, onTry = onQueryChange) }
                    else -> {
                        item(key = "recent") {
                            Row(
                                modifier = Modifier.fillMaxWidth().padding(start = 20.dp, end = 12.dp),
                                verticalAlignment = Alignment.CenterVertically
                            ) {
                                Text(
                                    text = stringResource(R.string.settings_search_recent),
                                    style = MaterialTheme.typography.titleMedium.copy(fontWeight = FontWeight.SemiBold),
                                    color = MaterialTheme.colorScheme.onBackground,
                                    modifier = Modifier.weight(1f)
                                )
                                TextButton(onClick = onForgetRecent) { Text(stringResource(R.string.settings_search_recent_clear)) }
                            }
                        }
                        items(recent, key = { it.id }) { entry ->
                            SettingsSearchResult(SettingsSearchHit(entry, 0, emptyList(), null), open)
                        }
                    }
                }
            }
        }
    }
}

/** A few names to try, short enough for a chip. */
internal fun pickSearchHints(names: List<String>, random: Random = Random.Default): List<String> =
    names.filter { it.length in 4..32 }.distinct().shuffled(random).take(4)

/** Before anything is typed: what can be looked for, with a few names to start from. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun SettingsSearchHint(names: List<String>, onTry: (String) -> Unit) {
    SettingsSearchCard {
        SettingsSearchMessage(
            icon = Icons.Rounded.Search,
            title = stringResource(R.string.settings_search_start_title),
            text = stringResource(R.string.settings_search_start_hint)
        )
        FlowRow(
            modifier = Modifier.fillMaxWidth().padding(start = 16.dp, end = 16.dp, bottom = 20.dp),
            horizontalArrangement = Arrangement.spacedBy(8.dp, Alignment.CenterHorizontally)
        ) {
            for (text in names) {
                FilterChip(
                    selected = false,
                    onClick = { onTry(text) },
                    label = { Text(text, maxLines = 1, overflow = TextOverflow.Ellipsis) },
                    shape = neonChipShape(),
                    colors = premiumFilterChipColors()
                )
            }
        }
    }
}

@Composable
private fun searchCardOutline() = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f))

@Composable
private fun SettingsSearchCard(content: @Composable ColumnScope.() -> Unit) {
    Surface(
        modifier = Modifier.fillMaxWidth().padding(horizontal = ScreenHorizontalPadding),
        shape = neonShape(24.dp),
        color = MaterialTheme.colorScheme.surface,
        tonalElevation = 2.dp,
        border = searchCardOutline()
    ) {
        Column(horizontalAlignment = Alignment.CenterHorizontally, content = content)
    }
}

/** The search box: ready to type in as soon as it opens. */
@Composable
private fun SettingsSearchField(query: String, onQueryChange: (String) -> Unit, modifier: Modifier = Modifier) {
    val focus = remember { FocusRequester() }
    val focusManager = LocalFocusManager.current
    val keyboard = LocalSoftwareKeyboardController.current
    LaunchedEffect(Unit) {
        focus.requestFocus()
        keyboard?.show()
    }
    val colors = MaterialTheme.colorScheme
    // A query put in from outside has the cursor after it, ready for more letters.
    var field by remember { mutableStateOf(TextFieldValue(query, TextRange(query.length))) }
    if (field.text != query) field = TextFieldValue(query, TextRange(query.length))
    OutlinedTextField(
        value = field,
        onValueChange = {
            field = it
            if (it.text != query) onQueryChange(it.text)
        },
        modifier = modifier
            .fillMaxWidth()
            .focusRequester(focus)
            .onPreviewKeyEvent { event ->
                // One line of text has no use for Down; without this a remote could not leave it.
                event.key == Key.DirectionDown && event.type == KeyEventType.KeyDown && focusManager.moveFocus(FocusDirection.Down)
            },
        singleLine = true,
        shape = neonShape(18.dp),
        placeholder = {
            Text(
                text = stringResource(R.string.settings_search_placeholder),
                color = colors.onSurfaceVariant.copy(alpha = 0.7f),
                maxLines = 1,
                overflow = TextOverflow.Ellipsis
            )
        },
        leadingIcon = { Icon(Icons.Rounded.Search, contentDescription = null, tint = colors.primary) },
        trailingIcon = if (query.isEmpty()) null else {
            {
                IconButton(onClick = { onQueryChange(""); focus.requestFocus() }) {
                    Icon(
                        Icons.Rounded.Close,
                        contentDescription = stringResource(R.string.catalog_search_clear),
                        tint = colors.onSurfaceVariant
                    )
                }
            }
        },
        keyboardOptions = KeyboardOptions(autoCorrectEnabled = false, imeAction = ImeAction.Search),
        keyboardActions = KeyboardActions(onSearch = { keyboard?.hide() }),
        colors = OutlinedTextFieldDefaults.colors(
            focusedBorderColor = colors.primary.copy(alpha = 0.6f),
            unfocusedBorderColor = colors.outlineVariant.copy(alpha = 0.5f),
            focusedContainerColor = colors.surfaceVariant.copy(alpha = 0.25f),
            unfocusedContainerColor = colors.surfaceVariant.copy(alpha = 0.25f)
        )
    )
}

/** One found option: its name with the match marked, where it is, and what else matched. */
@Composable
private fun SettingsSearchResult(hit: SettingsSearchHit, onOpen: (SettingsSearchEntry) -> Unit) {
    val entry = hit.entry
    val shape = neonShape(18.dp)
    val colors = MaterialTheme.colorScheme
    Surface(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = 16.dp),
        shape = shape,
        border = searchCardOutline(),
        color = colors.surfaceVariant.copy(alpha = 0.3f),
        onClick = rememberDebouncedClick { onOpen(entry) }
    ) {
        Row(
            modifier = Modifier.padding(14.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(14.dp)
        ) {
            Box(
                modifier = Modifier
                    .size(38.dp)
                    .clip(neonShape(12.dp))
                    .background(colors.primary.copy(alpha = 0.1f)),
                contentAlignment = Alignment.Center
            ) {
                Icon(entry.tab.icon, contentDescription = null, tint = colors.primary, modifier = Modifier.size(20.dp))
            }
            Column(modifier = Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(
                    text = markMatches(entry.title, hit.marks, SpanStyle(color = colors.primary, fontWeight = FontWeight.Bold)),
                    style = MaterialTheme.typography.bodyLarge,
                    color = colors.onSurface
                )
                Text(
                    text = entry.path,
                    style = MaterialTheme.typography.bodySmall,
                    color = colors.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                if (hit.snippet != null) {
                    Text(
                        text = hit.snippet,
                        style = MaterialTheme.typography.bodySmall,
                        color = colors.primary.copy(alpha = 0.85f),
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis
                    )
                }
            }
        }
    }
}

private fun markMatches(text: String, marks: List<IntRange>, style: SpanStyle): AnnotatedString = buildAnnotatedString {
    append(text)
    for (mark in marks) addStyle(style, mark.first, mark.last + 1)
}

@Composable
private fun SettingsSearchEmpty() {
    SettingsSearchMessage(
        icon = Icons.Rounded.SearchOff,
        title = stringResource(R.string.settings_search_no_results),
        text = stringResource(R.string.settings_search_no_results_hint)
    )
}

@Composable
private fun SettingsSearchMessage(icon: ImageVector, title: String, text: String) {
    val colors = MaterialTheme.colorScheme
    Column(
        modifier = Modifier.fillMaxWidth().padding(horizontal = 24.dp, vertical = 24.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        Box(
            modifier = Modifier
                .padding(bottom = 8.dp)
                .size(88.dp)
                .background(colors.primary.copy(alpha = 0.07f), CircleShape)
                .padding(12.dp)
                .background(colors.primary.copy(alpha = 0.13f), CircleShape),
            contentAlignment = Alignment.Center
        ) {
            Icon(icon, contentDescription = null, tint = colors.primary, modifier = Modifier.size(32.dp))
        }
        Text(
            text = title,
            style = MaterialTheme.typography.titleMedium.copy(fontWeight = FontWeight.SemiBold),
            color = colors.onSurface,
            textAlign = TextAlign.Center
        )
        Text(
            text = text,
            style = MaterialTheme.typography.bodyMedium,
            color = colors.onSurfaceVariant,
            textAlign = TextAlign.Center
        )
    }
}

/**
 * The option a search result leads to, until it has been pointed out. The option named [title]
 * shows itself; if none does (an option that is off leads to another), the item [key] is shown.
 */
@Stable
internal class SettingsJump(val tab: SettingsTab, val key: String?, val title: String) {
    var active by mutableStateOf(true)
        private set
    var taken = false
        private set

    /** Only the first option named [title] is pointed out. */
    fun take(): Boolean = !taken.also { taken = true }

    fun done() {
        active = false
    }
}

internal val LocalSettingsJump = compositionLocalOf<SettingsJump?> { null }

/** The key of the list item being composed. */
internal val LocalSettingsItemKey = compositionLocalOf<String?> { null }

/** How long an option that was jumped to stays marked, at the longest. */
internal const val SETTINGS_JUMP_TIME_MS = 2500L

/** Points the item [key] out when a search result leads to it and no option in it does so itself. */
@Composable
internal fun Modifier.settingsJumpRow(key: String): Modifier {
    val jump = LocalSettingsJump.current
    if (jump == null || jump.key != key || !jump.active) return this
    return settingsJumpHighlight(jump, neonShape(18.dp), inset = 8.dp, isRow = true)
}

/**
 * Points this option out when a search result leads to its [title], and scrolls to it inside a
 * long item. [inset] keeps the frame off the card's edge where the option spans all of it; one
 * below zero gives air to an option without a card of its own.
 */
@Composable
internal fun Modifier.settingsJumpAnchor(title: String, inset: Dp = 0.dp): Modifier {
    val jump = LocalSettingsJump.current
    if (jump == null || jump.title != title || jump.key != LocalSettingsItemKey.current || !jump.active) return this
    if (!remember(jump) { jump.take() }) return this
    val requester = remember(jump) { BringIntoViewRequester() }
    LaunchedEffect(jump) { requester.bringIntoView() }
    return bringIntoViewRequester(requester).settingsJumpHighlight(jump, neonShape(18.dp), inset)
}

/** Two soft pulses over the option, and the focus on it for a gamepad or a keyboard. */
@Composable
private fun Modifier.settingsJumpHighlight(jump: SettingsJump, shape: Shape, inset: Dp, isRow: Boolean = false): Modifier {
    val glow = remember(jump) { Animatable(0f) }
    val focus = remember(jump) { FocusRequester() }
    val inputMode = LocalInputModeManager.current
    LaunchedEffect(jump) {
        withFrameNanos {}
        if (isRow && jump.taken) return@LaunchedEffect
        // With touch only a text field could take it, and the keyboard would open.
        if (inputMode.inputMode != InputMode.Touch) focus.requestFocus()
        glow.animateTo(1f, tween(220))
        glow.animateTo(0.35f, tween(260))
        glow.animateTo(1f, tween(260))
        delay(450)
        glow.animateTo(0f, tween(600))
        jump.done()
    }
    val color = MaterialTheme.colorScheme.primary
    return focusRequester(focus).drawWithContent {
        drawContent()
        val strength = glow.value
        if (strength == 0f) return@drawWithContent
        val side = inset.toPx()
        val above = side.coerceAtMost(0f)
        val outline = shape.createOutline(Size(size.width - 2 * side, size.height - 2 * above), layoutDirection, this)
        translate(left = side, top = above) {
            drawOutline(outline, color, alpha = 0.14f * strength)
            drawOutline(outline, color, alpha = 0.9f * strength, style = Stroke(2.dp.toPx()))
        }
    }
}
