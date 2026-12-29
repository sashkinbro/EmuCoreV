// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.emulation

import android.content.Context
import android.net.Uri
import android.view.KeyEvent
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.focusable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.calculateZoom
import androidx.compose.foundation.gestures.detectVerticalDragGestures
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyListState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.BasicText
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.ArrowBack
import androidx.compose.material.icons.automirrored.rounded.LibraryBooks
import androidx.compose.material.icons.automirrored.rounded.MenuBook
import androidx.compose.material.icons.rounded.Add
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.DeleteOutline
import androidx.compose.material.icons.rounded.KeyboardArrowDown
import androidx.compose.material.icons.rounded.KeyboardArrowUp
import androidx.compose.material.icons.rounded.PictureAsPdf
import androidx.compose.material.icons.rounded.Search
import androidx.compose.material.icons.rounded.TextDecrease
import androidx.compose.material.icons.rounded.TextIncrease
import androidx.compose.material.icons.rounded.Translate
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.derivedStateOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.input.pointer.PointerEventPass
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.text.style.TextDirection
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.text.withStyle
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.DialogProperties
import androidx.core.content.edit
import androidx.core.text.HtmlCompat
import com.sbro.emucorev.R
import com.sbro.emucorev.core.LocalTvUiEnvironment
import com.sbro.emucorev.guides.Guide
import com.sbro.emucorev.guides.GuidePdf
import com.sbro.emucorev.guides.GuideStore
import com.sbro.emucorev.guides.GuideText
import com.sbro.emucorev.ui.common.AppAlertDialog
import com.sbro.emucorev.ui.common.AppDialog
import com.sbro.emucorev.ui.common.dialogCutoutPadding
import com.sbro.emucorev.ui.common.focusFrame
import com.sbro.emucorev.ui.common.safeLaunch
import com.sbro.emucorev.ui.common.showNoDocumentPickerMessage
import com.sbro.emucorev.ui.common.tvDialogContent
import com.sbro.emucorev.ui.theme.neon.neonButtonShape
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.style.Button
import com.sbro.emucorev.ui.theme.style.CircularProgressIndicator
import com.sbro.emucorev.ui.theme.style.IconButton
import com.sbro.emucorev.ui.theme.style.Surface
import com.sbro.emucorev.ui.theme.style.TextButton
import java.nio.charset.Charset
import kotlin.math.roundToInt
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.FlowPreview
import kotlinx.coroutines.flow.debounce
import kotlinx.coroutines.flow.drop
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * The walkthroughs of a game, read over it while it is paused. The one read last opens at the place where it was
 * left; without any there is the list, with the button to add a file.
 */
@Composable
internal fun GuideReader(gameKey: String, gameTitle: String, onClose: () -> Unit) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val store = remember(gameKey) { GuideStore(context.applicationContext, gameKey) }
    var guides by remember(store) { mutableStateOf<List<Guide>?>(null) }
    var open by remember(store) { mutableStateOf<Guide?>(null) }
    var adding by remember { mutableStateOf(false) }
    var problem by remember { mutableStateOf<Int?>(null) }

    suspend fun reload() {
        guides = withContext(Dispatchers.IO) { store.list() }
    }
    LaunchedEffect(store) {
        reload()
        open = guides?.firstOrNull()
    }
    fun read(guide: Guide) {
        val opened = guide.copy(openedAt = System.currentTimeMillis())
        open = opened
        scope.launch(Dispatchers.IO) { store.update(opened) }
    }
    fun add(uri: Uri) {
        adding = true
        problem = null
        scope.launch {
            val added = withContext(Dispatchers.IO) { store.add(uri) }
            reload()
            adding = false
            when (added) {
                is GuideStore.Added.Ok -> open = added.guide
                GuideStore.Added.TooLarge -> problem = R.string.guide_too_large
                GuideStore.Added.Unreadable -> problem = R.string.guide_unreadable
            }
        }
    }
    val picker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri -> if (uri != null) add(uri) }

    // Set while the search is open: Back leaves it first.
    var leaveSearch by remember { mutableStateOf<(() -> Unit)?>(null) }

    AppDialog(
        onDismissRequest = { (leaveSearch ?: onClose)() },
        properties = DialogProperties(dismissOnClickOutside = false, usePlatformDefaultWidth = false, decorFitsSystemWindows = false)
    ) {
        Surface(Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.background, contentColor = MaterialTheme.colorScheme.onBackground) {
            Box(Modifier.fillMaxSize().dialogCutoutPadding().padding(if (LocalTvUiEnvironment.current.enabled) 20.dp else 0.dp)) {
                val guide = open
                val list = guides
                when {
                    guide != null -> GuidePage(
                        store = store,
                        guide = guide,
                        gameTitle = gameTitle,
                        onGuides = {
                            problem = null
                            scope.launch { reload(); open = null }
                        },
                        onChange = { open = it },
                        onSearching = { leaveSearch = it },
                        onClose = onClose
                    )
                    list != null -> GuideList(
                        guides = list,
                        gameTitle = gameTitle,
                        adding = adding,
                        problem = problem,
                        onOpen = ::read,
                        onAdd = { picker.safeLaunch(FILES) { context.showNoDocumentPickerMessage() } },
                        onDelete = { scope.launch { withContext(Dispatchers.IO) { store.delete(it) }; reload() } },
                        onClose = onClose
                    )
                    else -> CircularProgressIndicator(Modifier.align(Alignment.Center))
                }
            }
        }
    }
}

@Composable
private fun GuideList(
    guides: List<Guide>,
    gameTitle: String,
    adding: Boolean,
    problem: Int?,
    onOpen: (Guide) -> Unit,
    onAdd: () -> Unit,
    onDelete: (Guide) -> Unit,
    onClose: () -> Unit
) {
    var deleting by remember { mutableStateOf<Guide?>(null) }
    val scheme = MaterialTheme.colorScheme
    Column(Modifier.fillMaxSize()) {
        GuideHeader(stringResource(R.string.guide_list), gameTitle, onClose) { }
        Column(
            Modifier.fillMaxSize().tvDialogContent().verticalScroll(rememberScrollState()).padding(horizontal = 20.dp, vertical = 12.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            if (guides.isEmpty()) {
                Icon(Icons.AutoMirrored.Rounded.MenuBook, null, Modifier.size(56.dp), tint = scheme.primary)
                Text(stringResource(R.string.guide_empty), style = MaterialTheme.typography.titleLarge, fontWeight = FontWeight.SemiBold)
                Text(
                    stringResource(R.string.guide_empty_text),
                    Modifier.widthIn(max = 560.dp),
                    style = MaterialTheme.typography.bodyMedium,
                    color = scheme.onSurfaceVariant,
                    textAlign = androidx.compose.ui.text.style.TextAlign.Center
                )
            }
            guides.forEach { guide ->
                Row(
                    Modifier.widthIn(max = 720.dp).fillMaxWidth(),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    Surface(onClick = { onOpen(guide) }, modifier = Modifier.weight(1f), shape = neonShape(18.dp), color = scheme.surface) {
                        Row(
                            Modifier.padding(horizontal = 16.dp, vertical = 12.dp),
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(14.dp)
                        ) {
                            Icon(
                                if (guide.kind == Guide.Kind.PDF) Icons.Rounded.PictureAsPdf else Icons.AutoMirrored.Rounded.MenuBook,
                                null,
                                tint = scheme.primary
                            )
                            Column(Modifier.weight(1f)) {
                                Text(guide.name, style = MaterialTheme.typography.titleMedium, maxLines = 2, overflow = TextOverflow.Ellipsis)
                                Text(
                                    stringResource(R.string.guide_read_percent, guide.percent),
                                    style = MaterialTheme.typography.bodySmall,
                                    color = scheme.onSurfaceVariant
                                )
                            }
                        }
                    }
                    GuideButton(Icons.Rounded.DeleteOutline, R.string.guide_delete) { deleting = guide }
                }
            }
            problem?.let { Text(stringResource(it), color = scheme.error, style = MaterialTheme.typography.bodyMedium) }
            Button(onClick = onAdd, enabled = !adding, shape = neonButtonShape()) {
                if (adding) CircularProgressIndicator(Modifier.size(20.dp), strokeWidth = 2.dp) else Icon(Icons.Rounded.Add, null)
                Text(stringResource(R.string.guide_add), Modifier.padding(start = 8.dp))
            }
        }
    }
    deleting?.let { guide ->
        AppAlertDialog(
            onDismissRequest = { deleting = null },
            icon = { Icon(Icons.Rounded.DeleteOutline, null, tint = scheme.error) },
            title = { Text(stringResource(R.string.guide_delete)) },
            text = { Text(stringResource(R.string.guide_delete_text, guide.name)) },
            confirmButton = {
                TextButton(onClick = { deleting = null; onDelete(guide) }) { Text(stringResource(R.string.guide_delete_confirm), color = scheme.error) }
            },
            dismissButton = { TextButton(onClick = { deleting = null }) { Text(stringResource(android.R.string.cancel)) } }
        )
    }
}

@Composable
private fun GuideHeader(title: String, subtitle: String, onBack: () -> Unit, actions: @Composable RowScope.() -> Unit) {
    val narrow = LocalConfiguration.current.screenWidthDp < 600
    @Composable
    fun Name(modifier: Modifier) = Row(modifier, verticalAlignment = Alignment.CenterVertically) {
        GuideButton(Icons.AutoMirrored.Rounded.ArrowBack, R.string.guide_close, onClick = onBack)
        Column(Modifier.padding(start = 6.dp)) {
            Text(title, style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Text(
                subtitle,
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis
            )
        }
    }
    if (narrow) Column(Modifier.fillMaxWidth().padding(horizontal = 6.dp, vertical = 4.dp)) {
        Name(Modifier.fillMaxWidth())
        Row(Modifier.align(Alignment.End), content = actions)
    } else Row(Modifier.fillMaxWidth().padding(horizontal = 8.dp, vertical = 4.dp), verticalAlignment = Alignment.CenterVertically) {
        Name(Modifier.weight(1f))
        actions()
    }
}

@Composable
private fun GuideButton(icon: ImageVector, label: Int, enabled: Boolean = true, onClick: () -> Unit) {
    IconButton(onClick = onClick, enabled = enabled) { Icon(icon, stringResource(label)) }
}

private sealed interface GuideContent {
    val length: Int

    data class Lines(val lines: List<String>) : GuideContent {
        val columns = GuideText.columns(lines)
        val preformatted = GuideText.preformatted(lines)
        override val length get() = lines.size
    }

    data class Pages(val pdf: GuidePdf) : GuideContent {
        override val length get() = pdf.shapes.size
    }

    data object Broken : GuideContent {
        override val length get() = 0
    }
}

private fun load(store: GuideStore, guide: Guide, language: String): GuideContent = runCatching {
    val file = store.file(guide)
    if (guide.kind == Guide.Kind.PDF) return@runCatching GuideContent.Pages(GuidePdf(file))
    val bytes = file.readBytes()
    val charset = guide.charset?.let { runCatching { Charset.forName(it) }.getOrNull() } ?: GuideText.detect(bytes, language)
    val text = GuideText.decode(bytes, charset)
    GuideContent.Lines(
        GuideText.lines(
            if (guide.kind != Guide.Kind.HTML) text
            else GuideText.fromHtml(text) { HtmlCompat.fromHtml(it, HtmlCompat.FROM_HTML_MODE_COMPACT).toString() }
        ).ifEmpty { listOf("") }
    )
}.getOrDefault(GuideContent.Broken)

@OptIn(FlowPreview::class)
@Composable
private fun GuidePage(
    store: GuideStore,
    guide: Guide,
    gameTitle: String,
    onGuides: () -> Unit,
    onChange: (Guide) -> Unit,
    onSearching: ((() -> Unit)?) -> Unit,
    onClose: () -> Unit
) {
    val context = LocalContext.current
    val language = LocalConfiguration.current.locales[0].language
    var content by remember(guide.id, guide.charset) { mutableStateOf<GuideContent?>(null) }
    LaunchedEffect(guide.id, guide.charset) { content = withContext(Dispatchers.IO) { load(store, guide, language) } }
    DisposableEffect(content) {
        val pages = (content as? GuideContent.Pages)?.pdf
        onDispose { if (pages != null) CoroutineScope(Dispatchers.IO).launch { pages.close() } }
    }

    val state = remember(guide.id) { LazyListState(guide.position) }
    val current by rememberUpdatedState(guide)
    val length = content?.length ?: 0
    // The place is kept as a share of the line: with another text size, or on another screen, lines have another height.
    fun place() = current.copy(
        position = state.firstVisibleItemIndex,
        offset = state.layoutInfo.visibleItemsInfo.firstOrNull()?.let { it.offset.coerceAtMost(0) * -1000 / it.size.coerceAtLeast(1) } ?: 0,
        percent = (state.readShare(length) * 100).roundToInt()
    )
    if (length > 0) {
        LaunchedEffect(state, length) {
            snapshotFlow { state.layoutInfo.visibleItemsInfo.firstOrNull()?.size }.let { sizes ->
                sizes.collect { size ->
                    if (size == null) return@collect
                    state.scroll { scrollBy(size * guide.offset / 1000f) }
                    throw kotlinx.coroutines.CancellationException()
                }
            }
        }
        LaunchedEffect(state, length) {
            snapshotFlow { state.firstVisibleItemIndex to state.firstVisibleItemScrollOffset }.drop(1).debounce(800).collect {
                val now = place()
                withContext(Dispatchers.IO) { store.update(now) }
            }
        }
        DisposableEffect(state, length) {
            onDispose {
                val last = place()
                CoroutineScope(Dispatchers.IO).launch { if (store.file(last).exists()) store.update(last) }
            }
        }
    }

    val settings = remember { context.getSharedPreferences("guides", Context.MODE_PRIVATE) }
    var zoom by remember { mutableFloatStateOf(settings.getFloat("zoom", 1f).coerceIn(MIN_ZOOM, MAX_ZOOM)) }
    fun zoomBy(factor: Float) {
        zoom = (zoom * factor).coerceIn(MIN_ZOOM, MAX_ZOOM)
        settings.edit { putFloat("zoom", zoom) }
    }

    var searching by remember(guide.id) { mutableStateOf(false) }
    var query by remember(guide.id) { mutableStateOf("") }
    val lines = (content as? GuideContent.Lines)?.lines
    val found by produceState(emptyList<Int>(), lines, query.trim()) {
        val wanted = query.trim()
        value = if (lines == null || wanted.length < 2) emptyList() else withContext(Dispatchers.Default) {
            lines.indices.filter { lines[it].contains(wanted, ignoreCase = true) }
        }
    }
    var match by remember(found) { mutableIntStateOf(-1) }
    val scope = rememberCoroutineScope()
    fun next(step: Int) {
        if (found.isEmpty()) return
        // The first step goes on from the place on the screen.
        match = if (match >= 0) (match + step).mod(found.size) else {
            val here = state.firstVisibleItemIndex
            if (step > 0) found.indexOfFirst { it >= here }.coerceAtLeast(0) else found.indexOfLast { it < here }.let { if (it < 0) found.lastIndex else it }
        }
        scope.launch { state.scrollToItem((found[match] - LINES_ABOVE_MATCH).coerceAtLeast(0)) }
    }

    val reading = remember { FocusRequester() }
    val tools = remember { FocusRequester() }
    var choosingCharset by remember { mutableStateOf(false) }
    fun endSearch() {
        searching = false
        query = ""
        val _ = runCatching { reading.requestFocus() }
    }
    DisposableEffect(searching) {
        onSearching(if (searching) ::endSearch else null)
        onDispose { onSearching(null) }
    }

    Column(Modifier.fillMaxSize()) {
        val percent by remember(state, length) { derivedStateOf { (state.readShare(length) * 100).roundToInt() } }
        GuideHeader(guide.name, stringResource(R.string.guide_place, gameTitle, percent), onClose) {
            Box(Modifier.focusRequester(tools)) {
                GuideButton(Icons.AutoMirrored.Rounded.LibraryBooks, R.string.guide_list) {
                    scope.launch {
                        // Written before the list is read: it shows how far this guide is read.
                        if (length > 0) place().let { withContext(Dispatchers.IO) { store.update(it) } }
                        onGuides()
                    }
                }
            }
            if (lines != null) GuideButton(Icons.Rounded.Search, R.string.guide_search) { if (searching) endSearch() else searching = true }
            GuideButton(Icons.Rounded.TextDecrease, R.string.guide_smaller, zoom > MIN_ZOOM) { zoomBy(1 / ZOOM_STEP) }
            GuideButton(Icons.Rounded.TextIncrease, R.string.guide_larger, zoom < MAX_ZOOM) { zoomBy(ZOOM_STEP) }
            if (lines != null) GuideButton(Icons.Rounded.Translate, R.string.guide_encoding) { choosingCharset = true }
        }
        if (searching) GuideSearch(
            query = query,
            onQuery = { query = it },
            result = when {
                query.trim().length < 2 -> ""
                found.isEmpty() -> stringResource(R.string.guide_search_none)
                match < 0 -> found.size.toString()
                else -> "${match + 1} / ${found.size}"
            },
            enabled = found.isNotEmpty(),
            onStep = ::next,
            onClose = ::endSearch
        )
        val shown = content
        Box(
            Modifier
                .weight(1f)
                .fillMaxWidth()
                .guideKeys(state, reading, onTools = { val _ = runCatching { tools.requestFocus() } }, onSearch = { if (lines != null) searching = true })
                .pinch(::zoomBy)
        ) {
            when (shown) {
                null -> CircularProgressIndicator(Modifier.align(Alignment.Center))
                GuideContent.Broken -> Text(
                    stringResource(R.string.guide_unreadable),
                    Modifier.align(Alignment.Center).padding(24.dp),
                    color = MaterialTheme.colorScheme.error
                )
                is GuideContent.Lines -> GuideLines(shown, state, zoom, query.trim().takeIf { searching && it.length >= 2 }, found.getOrNull(match))
                is GuideContent.Pages -> GuidePages(shown.pdf, state, zoom)
            }
            if (length > 1) GuideScroller(state, length, Modifier.align(Alignment.CenterEnd))
        }
        LaunchedEffect(shown != null) { val _ = runCatching { reading.requestFocus() } }
    }

    if (choosingCharset) AppAlertDialog(
        onDismissRequest = { choosingCharset = false },
        icon = { Icon(Icons.Rounded.Translate, null, tint = MaterialTheme.colorScheme.primary) },
        title = { Text(stringResource(R.string.guide_encoding)) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Text(stringResource(R.string.guide_encoding_text), style = MaterialTheme.typography.bodyMedium)
                (listOf<String?>(null) + GuideText.CHARSETS).forEach { name ->
                    val chosen = name == guide.charset
                    val shape = neonShape(12.dp)
                    Text(
                        name ?: stringResource(R.string.guide_encoding_auto),
                        Modifier
                            .fillMaxWidth()
                            .focusFrame(shape, outlined = chosen)
                            .clip(shape)
                            .background(if (chosen) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceContainerHigh)
                            .clickable {
                                choosingCharset = false
                                val changed = place().copy(charset = name)
                                onChange(changed)
                                CoroutineScope(Dispatchers.IO).launch { store.update(changed) }
                            }
                            .padding(horizontal = 14.dp, vertical = 10.dp),
                        color = if (chosen) MaterialTheme.colorScheme.onPrimaryContainer else MaterialTheme.colorScheme.onSurface
                    )
                }
            }
        },
        confirmButton = { TextButton(onClick = { choosingCharset = false }) { Text(stringResource(R.string.guide_close)) } }
    )
}

@Composable
private fun GuideSearch(
    query: String,
    onQuery: (String) -> Unit,
    result: String,
    enabled: Boolean,
    onStep: (Int) -> Unit,
    onClose: () -> Unit
) {
    val field = remember { FocusRequester() }
    LaunchedEffect(Unit) { val _ = runCatching { field.requestFocus() } }
    Row(
        Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 2.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        OutlinedTextField(
            value = query,
            onValueChange = onQuery,
            modifier = Modifier.weight(1f).focusRequester(field),
            singleLine = true,
            shape = neonShape(16.dp),
            placeholder = { Text(stringResource(R.string.guide_search_hint), maxLines = 1) },
            suffix = { Text(result, style = MaterialTheme.typography.bodySmall) },
            keyboardOptions = KeyboardOptions(imeAction = ImeAction.Search),
            keyboardActions = KeyboardActions(onSearch = { onStep(1) })
        )
        GuideButton(Icons.Rounded.KeyboardArrowUp, R.string.guide_search_previous, enabled) { onStep(-1) }
        GuideButton(Icons.Rounded.KeyboardArrowDown, R.string.guide_search_next, enabled) { onStep(1) }
        GuideButton(Icons.Rounded.Close, R.string.guide_search_close, onClick = onClose)
    }
}

@Composable
private fun GuideLines(content: GuideContent.Lines, state: LazyListState, zoom: Float, query: String?, match: Int?) = BoxWithConstraints {
    val scheme = MaterialTheme.colorScheme
    val measurer = rememberTextMeasurer()
    val density = LocalDensity.current
    val tv = LocalTvUiEnvironment.current.enabled
    val family = if (content.preformatted) FontFamily.Monospace else MaterialTheme.typography.bodyLarge.fontFamily
    val room = with(density) { (maxWidth - SIDE * 2).toPx() }
    // How wide all columns are for a text size of 1.
    val columns = remember(content.columns, density) {
        measurer.measure("MMMMMMMMMM", TextStyle(fontFamily = FontFamily.Monospace, fontSize = 100.sp)).size.width / 1000f * (content.columns + 0.5f)
    }
    // A drawing or a table keeps its shape when the whole line fits; below a readable size the lines wrap instead.
    val size = if (content.preformatted) (room / columns).coerceIn(if (tv) 13f else 9f, if (tv) 24f else 18f) else if (tv) 20f else 16f
    // The text stands in the middle, and a longer line still has the room to its right.
    val start = if (content.preformatted) with(density) { ((room - columns * size * zoom) / 2).coerceAtLeast(0f).toDp() } else 0.dp
    val style = TextStyle(
        color = scheme.onBackground,
        fontFamily = family,
        fontSize = (size * zoom).sp,
        lineHeight = (size * zoom * if (content.preformatted) 1.25f else 1.5f).sp,
        textDirection = TextDirection.Content
    )
    val mark = SpanStyle(background = scheme.primary, color = scheme.onPrimary)
    // The columns of a walkthrough go from left to right whatever the language of the app is.
    CompositionLocalProvider(LocalLayoutDirection provides LayoutDirection.Ltr) {
        LazyColumn(Modifier.fillMaxSize(), state, horizontalAlignment = Alignment.CenterHorizontally) {
            items(content.lines.size) { index ->
                val line = content.lines[index].ifEmpty { " " }
                val modifier = Modifier
                    .then(if (content.preformatted) Modifier else Modifier.widthIn(max = 760.dp))
                    .fillMaxWidth()
                    .then(if (index == match) Modifier.background(scheme.primary.copy(alpha = 0.16f)) else Modifier)
                    .padding(start = SIDE + start, end = SIDE)
                if (query != null && line.contains(query, ignoreCase = true)) BasicText(
                    buildAnnotatedString {
                        var from = 0
                        while (true) {
                            val at = line.indexOf(query, from, ignoreCase = true)
                            if (at < 0) break
                            append(line, from, at)
                            withStyle(mark) { append(line, at, at + query.length) }
                            from = at + query.length
                        }
                        append(line, from, line.length)
                    },
                    modifier,
                    style
                ) else BasicText(line, modifier, style)
            }
        }
    }
}

@Composable
private fun GuidePages(pdf: GuidePdf, state: LazyListState, zoom: Float) = BoxWithConstraints(contentAlignment = Alignment.TopCenter) {
    val room = maxWidth
    val page = minOf(room, 900.dp) * zoom
    val pixels = with(LocalDensity.current) { page.roundToPx() }
    Box(Modifier.fillMaxSize().horizontalScroll(rememberScrollState()), contentAlignment = Alignment.TopCenter) {
        LazyColumn(Modifier.width(maxOf(page, room)), state, horizontalAlignment = Alignment.CenterHorizontally) {
            items(pdf.shapes.size) { index ->
                val picture by produceState<androidx.compose.ui.graphics.ImageBitmap?>(null, index, pixels) {
                    value = withContext(Dispatchers.IO) { runCatching { pdf.page(index, pixels)?.asImageBitmap() }.getOrNull() }
                }
                Box(Modifier.padding(bottom = 8.dp).size(page, page * pdf.shapes[index]).background(androidx.compose.ui.graphics.Color.White)) {
                    picture?.let { Image(it, null, Modifier.fillMaxSize(), contentScale = ContentScale.FillBounds) }
                }
            }
        }
    }
}

/** The items on the screen, counted in parts of an item. */
private fun LazyListState.itemsInSight(): Float = layoutInfo.visibleItemsInfo.sumOf { item ->
    val shown = minOf(item.offset + item.size, layoutInfo.viewportEndOffset) - maxOf(item.offset, 0)
    shown.coerceAtLeast(0) / item.size.coerceAtLeast(1).toDouble()
}.toFloat()

/** How far the text is scrolled: 0 at its beginning, 1 when its end is on the screen. */
private fun LazyListState.readShare(length: Int): Float {
    val first = layoutInfo.visibleItemsInfo.firstOrNull() ?: return 0f
    if (!canScrollForward) return 1f
    val above = first.index + (-first.offset).coerceAtLeast(0) / first.size.coerceAtLeast(1).toFloat()
    return (above / (length - itemsInSight()).coerceAtLeast(1f)).coerceIn(0f, 1f)
}

/** The bar at the edge: how far the text is read, and with a finger a quick way through a long one. */
@Composable
private fun GuideScroller(state: LazyListState, length: Int, modifier: Modifier) = BoxWithConstraints(modifier.width(28.dp).fillMaxHeight()) {
    val scope = rememberCoroutineScope()
    val height = constraints.maxHeight
    val thumb = with(LocalDensity.current) { THUMB.roundToPx() }
    val color = MaterialTheme.colorScheme.primary
    Box(
        Modifier
            .fillMaxSize()
            .pointerInput(length, height) {
                detectVerticalDragGestures { change, _ ->
                    change.consume()
                    val share = ((change.position.y - thumb / 2f) / (height - thumb).coerceAtLeast(1)).coerceIn(0f, 1f)
                    scope.launch { state.scrollToItem((share * (length - state.itemsInSight())).roundToInt().coerceAtLeast(0)) }
                }
            }
    ) {
        Box(
            Modifier
                .align(Alignment.TopEnd)
                .offset { IntOffset(0, ((height - thumb) * state.readShare(length)).roundToInt()) }
                .padding(end = 4.dp)
                .size(5.dp, THUMB)
                .clip(neonShape(3.dp))
                .background(color.copy(alpha = 0.7f))
        )
    }
}

/**
 * A remote or a gamepad reads without leaving the text: up and down move it, left, right and the shoulder buttons turn a
 * page, OK goes to the buttons above.
 */
private fun Modifier.guideKeys(state: LazyListState, focus: FocusRequester, onTools: () -> Unit, onSearch: () -> Unit): Modifier =
    onPreviewKeyEvent { event ->
        val key = event.nativeKeyEvent
        val view = (state.layoutInfo.viewportEndOffset - state.layoutInfo.viewportStartOffset).toFloat()
        val by = when (key.keyCode) {
            KeyEvent.KEYCODE_DPAD_DOWN -> view * LINE_SHARE
            KeyEvent.KEYCODE_DPAD_UP -> if (!state.canScrollBackward && key.repeatCount == 0) null else -view * LINE_SHARE
            KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_BUTTON_R1, KeyEvent.KEYCODE_PAGE_DOWN, KeyEvent.KEYCODE_CHANNEL_DOWN -> view * PAGE_SHARE
            KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_PAGE_UP, KeyEvent.KEYCODE_CHANNEL_UP -> -view * PAGE_SHARE
            KeyEvent.KEYCODE_DPAD_CENTER, KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER, KeyEvent.KEYCODE_BUTTON_A -> null
            KeyEvent.KEYCODE_BUTTON_Y, KeyEvent.KEYCODE_BUTTON_X -> {
                if (key.action == KeyEvent.ACTION_UP) onSearch()
                return@onPreviewKeyEvent true
            }
            else -> return@onPreviewKeyEvent false
        }
        if (by != null) {
            if (key.action == KeyEvent.ACTION_DOWN) state.dispatchRawDelta(by)
        } else if (key.keyCode == KeyEvent.KEYCODE_DPAD_UP) {
            // On press, or the release of the key that brought the text to its start would leave it.
            if (key.action == KeyEvent.ACTION_DOWN) onTools()
        } else if (key.action == KeyEvent.ACTION_UP) onTools()
        true
    }.focusRequester(focus).focusable()

/** Two fingers change the size of the text or of the page. */
private fun Modifier.pinch(onZoom: (Float) -> Unit): Modifier = pointerInput(Unit) {
    awaitEachGesture {
        awaitFirstDown(requireUnconsumed = false, pass = PointerEventPass.Initial)
        do {
            val event = awaitPointerEvent(PointerEventPass.Initial)
            if (event.changes.count { it.pressed } >= 2) {
                val change = event.calculateZoom()
                if (change != 1f) onZoom(change)
                event.changes.forEach { it.consume() }
            }
        } while (event.changes.any { it.pressed })
    }
}

/** Many file managers and clouds do not know the type of a walkthrough, so any file may be chosen; its content is checked. */
private val FILES = arrayOf("*/*")
private const val MIN_ZOOM = 0.6f
private const val MAX_ZOOM = 3f
private const val ZOOM_STEP = 1.12f
private const val LINES_ABOVE_MATCH = 3
private const val LINE_SHARE = 0.14f
private const val PAGE_SHARE = 0.88f
private val SIDE = 16.dp
private val THUMB = 44.dp
