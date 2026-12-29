// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.files

import android.content.ActivityNotFoundException
import android.text.format.Formatter
import android.widget.Toast
import androidx.activity.compose.BackHandler
import androidx.activity.compose.ManagedActivityResultLauncher
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.background
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyListState
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.relocation.BringIntoViewRequester
import androidx.compose.foundation.relocation.bringIntoViewRequester
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.DriveFileMove
import androidx.compose.material.icons.automirrored.rounded.InsertDriveFile
import androidx.compose.material.icons.automirrored.rounded.NoteAdd
import androidx.compose.material.icons.rounded.CheckBox
import androidx.compose.material.icons.rounded.CheckBoxOutlineBlank
import androidx.compose.material.icons.rounded.Checklist
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.ContentCopy
import androidx.compose.material.icons.rounded.ContentPaste
import androidx.compose.material.icons.rounded.CreateNewFolder
import androidx.compose.material.icons.rounded.DeleteOutline
import androidx.compose.material.icons.rounded.Description
import androidx.compose.material.icons.rounded.DriveFolderUpload
import androidx.compose.material.icons.rounded.Edit
import androidx.compose.material.icons.rounded.Folder
import androidx.compose.material.icons.rounded.FolderOpen
import androidx.compose.material.icons.rounded.FolderZip
import androidx.compose.material.icons.rounded.Image
import androidx.compose.material.icons.rounded.MoreVert
import androidx.compose.material.icons.rounded.SaveAlt
import androidx.compose.material.icons.rounded.SelectAll
import androidx.compose.material.icons.rounded.Unarchive
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.input.InputMode
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalInputModeManager
import androidx.compose.ui.platform.LocalWindowInfo
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextRange
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.TextFieldValue
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.viewmodel.compose.viewModel
import com.sbro.emucorev.R
import com.sbro.emucorev.data.files.AppFileEntry
import com.sbro.emucorev.data.files.AppFileStore
import com.sbro.emucorev.data.files.FileConflict
import com.sbro.emucorev.ui.common.AppAlertDialog
import com.sbro.emucorev.ui.common.DestructiveConfirmDialog
import com.sbro.emucorev.ui.common.FadingLazyColumn
import com.sbro.emucorev.ui.common.ScreenTopBar
import com.sbro.emucorev.ui.common.StickyTabHeader
import com.sbro.emucorev.ui.common.appScreenTopPadding
import com.sbro.emucorev.ui.common.fadingHorizontalScroll
import com.sbro.emucorev.ui.common.focusFrame
import com.sbro.emucorev.ui.common.navigationBarsHorizontalPaddingValues
import com.sbro.emucorev.ui.common.rememberStickyTabHeaderPinned
import com.sbro.emucorev.ui.common.showNoDocumentPickerMessage
import com.sbro.emucorev.ui.common.stickyTabTopInset
import com.sbro.emucorev.ui.theme.ScreenHorizontalPadding
import com.sbro.emucorev.ui.theme.neon.neonButtonShape
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.style.CircularProgressIndicator
import com.sbro.emucorev.ui.theme.style.FilledTonalButton
import com.sbro.emucorev.ui.theme.style.IconButton
import com.sbro.emucorev.ui.theme.style.LinearProgressIndicator
import com.sbro.emucorev.ui.theme.style.OutlinedButton
import com.sbro.emucorev.ui.theme.style.Surface
import com.sbro.emucorev.ui.theme.style.TextButton
import java.io.File
import java.text.DateFormat
import java.util.Date
import kotlinx.coroutines.launch

/** The app's own files: Android keeps other file managers out of this folder, but the app itself may work in it. */
@Composable
fun FileManagerScreen(onBackClick: () -> Unit) {
    val viewModel: FileManagerViewModel = viewModel()
    val state by viewModel.state.collectAsState()
    val context = LocalContext.current
    val inputMode = LocalInputModeManager.current

    var menuFor by remember { mutableStateOf<FileRow?>(null) }
    var renaming by remember { mutableStateOf<File?>(null) }
    var creating by remember { mutableStateOf(false) }
    var deleting by remember { mutableStateOf<List<File>?>(null) }
    // Kept with the page, for the system picker may outlive it.
    var saving by rememberSaveable { mutableStateOf<List<String>>(emptyList()) }

    LaunchedEffect(viewModel) {
        viewModel.messages.collect { Toast.makeText(context, it, Toast.LENGTH_LONG).show() }
    }

    val filesPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenMultipleDocuments(), viewModel::addFiles)
    val folderPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
        uri?.let(viewModel::addFolder)
    }
    val fileSaver = rememberLauncherForActivityResult(
        ActivityResultContracts.CreateDocument("application/octet-stream")
    ) { uri ->
        val file = saving.firstOrNull()
        saving = emptyList()
        if (uri != null && file != null) viewModel.saveFile(File(file), uri)
    }
    val folderSaver = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
        val files = saving
        saving = emptyList()
        if (uri != null && files.isNotEmpty()) viewModel.saveInto(files.map(::File), uri)
    }
    fun <T> ManagedActivityResultLauncher<T, *>.open(input: T) = try {
        launch(input)
    } catch (_: ActivityNotFoundException) {
        context.showNoDocumentPickerMessage()
    }

    fun saveToDevice(files: List<File>) {
        saving = files.map(File::getPath)
        // A single file can go right into Downloads, which Android does not give as a whole folder.
        val single = files.singleOrNull()?.takeIf(File::isFile)
        if (single != null) fileSaver.open(single.name) else folderSaver.open(null)
    }

    BackHandler(enabled = state.folder != null || state.marked != null) {
        if (state.marked != null) viewModel.stopMarking() else viewModel.up()
    }

    // Each folder keeps its place in the list while the screen is open.
    val lists = remember { mutableMapOf<String?, LazyListState>() }
    val list = lists.getOrPut(state.folder?.path) { LazyListState() }
    // The buttons change with what is being done.
    val toolbar = when {
        state.marked != null -> Toolbar.MARKING
        state.clipboard != null -> Toolbar.PASTING
        else -> Toolbar.ADDING
    }
    val pasteLabel = if (state.clipboard?.move == true) R.string.files_move_here else R.string.files_paste_here
    val firstButton = when (toolbar) {
        Toolbar.MARKING -> R.string.files_mark_all
        Toolbar.PASTING -> if (state.writable) pasteLabel else R.string.cancel
        Toolbar.ADDING -> if (state.writable) R.string.files_add_files else R.string.files_mark
    }

    // Where a gamepad is. A window over the screen takes the focus away, so it is put back once that has closed.
    val focus = remember { FocusMemory() }
    val inFront = LocalWindowInfo.current.isWindowFocused
    LaunchedEffect(state.page, state.focusOn, state.rows, toolbar, inFront) {
        if (state.loading || !inFront) return@LaunchedEffect
        val files = state.rows.map { it.entry.file }
        val opened = focus.page != state.page || (state.focusOn != null && focus.shown != state.focusOn)
        val last = focus.last
        val next: Any = when {
            opened -> state.focusOn?.takeIf { it in files } ?: files.firstOrNull() ?: firstButton
            focus.toolbar != toolbar -> firstButton
            // What was there is gone, so whatever has moved into its place.
            last == null || (last is RowPart && last.file !in files) ->
                files.getOrNull(focus.row.coerceAtMost(files.lastIndex)) ?: firstButton
            else -> last
        }
        focus.page = state.page
        focus.shown = state.focusOn
        focus.toolbar = toolbar
        focus.last = if (next is File) RowPart(next) else next
        val row = files.indexOf((focus.last as? RowPart)?.file)
        if (row >= 0) focus.row = row
        if (opened && state.focusOn != null && row >= 0) {
            // The new rows have to be laid out before it is known which of them are in sight.
            withFrameNanos { }
            val pinned = list.pinnedHeight()
            val shown = list.layoutInfo.visibleItemsInfo.firstOrNull { it.index == row + ROWS_START }
            if (shown == null || shown.offset < pinned) list.scrollToItem(row + ROWS_START, -pinned)
        }
        if (inputMode.inputMode != InputMode.Keyboard) return@LaunchedEffect
        repeat(2) { withFrameNanos { } }
        focus.request()
    }

    val bottomInset = WindowInsets.navigationBars.asPaddingValues().calculateBottomPadding()
    val pinnedInset = stickyTabTopInset()
    val topBarInset = (appScreenTopPadding() - pinnedInset).coerceAtLeast(0.dp)
    val buttonsPinned = rememberStickyTabHeaderPinned(list, BUTTONS)
    // Each set of buttons starts from its first one.
    val buttonsScroll = remember(toolbar) { ScrollState(0) }
    val marked = state.marked
    val clipboard = state.clipboard
    FadingLazyColumn(
        modifier = Modifier
            .fillMaxSize()
            .background(MaterialTheme.colorScheme.background)
            .padding(navigationBarsHorizontalPaddingValues())
            .padding(top = pinnedInset),
        state = list,
        contentPadding = PaddingValues(bottom = 24.dp + bottomInset),
        verticalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        // Goes away with the list, as on the other screens: only the buttons stay.
        item(key = "files-top") {
            Column(Modifier.fillMaxWidth().padding(horizontal = ScreenHorizontalPadding)) {
                ScreenTopBar(
                    title = stringResource(R.string.files_title),
                    onBackClick = { if (!viewModel.up()) onBackClick() },
                    modifier = Modifier.padding(top = topBarInset, bottom = 10.dp)
                )
                Text(
                    text = when {
                        marked != null -> stringResource(R.string.files_marked, marked.size)
                        clipboard != null -> stringResource(
                            if (clipboard.move) R.string.files_to_move else R.string.files_to_copy, clipboard.files.size
                        ) + pathSuffix(state.path)
                        state.path.isEmpty() -> stringResource(R.string.files_intro)
                        // Greyed out buttons need a word of why.
                        !state.writable -> state.path.joinToString(" / ") + "\n" + stringResource(R.string.files_fixed_note)
                        else -> state.path.joinToString(" / ")
                    },
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 4,
                    overflow = TextOverflow.Ellipsis
                )
            }
        }
        stickyHeader(key = BUTTONS) {
            StickyTabHeader(showDivider = buttonsPinned) {
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .fadingHorizontalScroll(buttonsScroll)
                        .padding(horizontal = ScreenHorizontalPadding, vertical = 4.dp),
                    horizontalArrangement = Arrangement.spacedBy(10.dp)
                ) {
                    when (toolbar) {
                        Toolbar.MARKING -> {
                            val files = marked.orEmpty().toList()
                            val changeable = files.isNotEmpty() && state.rows.none { it.entry.file in marked.orEmpty() && !it.changeable }
                            ToolButton(Icons.Rounded.SelectAll, R.string.files_mark_all, focus) { viewModel.markAll() }
                            ToolButton(Icons.Rounded.ContentCopy, R.string.files_copy, focus, enabled = files.isNotEmpty()) { viewModel.take(files, move = false) }
                            ToolButton(Icons.AutoMirrored.Rounded.DriveFileMove, R.string.files_move, focus, enabled = changeable) { viewModel.take(files, move = true) }
                            ToolButton(Icons.Rounded.SaveAlt, R.string.files_save, focus, enabled = files.isNotEmpty()) { saveToDevice(files) }
                            ToolButton(Icons.Rounded.DeleteOutline, R.string.drive_delete, focus, enabled = changeable) { deleting = files }
                            ToolButton(Icons.Rounded.Close, R.string.cancel, focus) { viewModel.stopMarking() }
                        }
                        Toolbar.PASTING -> {
                            ToolButton(
                                Icons.Rounded.ContentPaste,
                                pasteLabel, focus, enabled = state.writable
                            ) { viewModel.paste() }
                            ToolButton(Icons.Rounded.CreateNewFolder, R.string.files_new_folder, focus, enabled = state.writable) { creating = true }
                            ToolButton(Icons.Rounded.Close, R.string.cancel, focus) { viewModel.dropClipboard() }
                        }
                        Toolbar.ADDING -> {
                            ToolButton(Icons.AutoMirrored.Rounded.NoteAdd, R.string.files_add_files, focus, enabled = state.writable) {
                                filesPicker.open(arrayOf("*/*"))
                            }
                            ToolButton(Icons.Rounded.DriveFolderUpload, R.string.files_add_folder, focus, enabled = state.writable) { folderPicker.open(null) }
                            ToolButton(Icons.Rounded.CreateNewFolder, R.string.files_new_folder, focus, enabled = state.writable) { creating = true }
                            ToolButton(Icons.Rounded.Checklist, R.string.files_mark, focus, enabled = state.rows.isNotEmpty()) { viewModel.startMarking() }
                        }
                    }
                }
            }
        }
        if (state.loading) {
            item { CircularProgressIndicator(Modifier.padding(horizontal = ScreenHorizontalPadding).padding(18.dp).size(22.dp), strokeWidth = 2.dp) }
        } else if (state.rows.isEmpty()) {
            item {
                EmptyFolderCard(
                    modifier = Modifier.padding(horizontal = ScreenHorizontalPadding),
                    hint = when {
                        !state.writable -> null
                        clipboard != null -> stringResource(
                            R.string.files_empty_paste,
                            stringResource(if (clipboard.move) R.string.files_move_here else R.string.files_paste_here)
                        )
                        else -> stringResource(R.string.files_empty_hint)
                    }
                )
            }
        }
        items(state.rows, key = { it.entry.file.path }) { row ->
            val file = row.entry.file
            FileRowCard(
                row = row,
                marked = marked?.contains(file),
                focus = focus,
                modifier = Modifier.padding(horizontal = ScreenHorizontalPadding).keptBelow { list.pinnedHeight() },
                onClick = {
                    when {
                        marked != null -> viewModel.toggle(file)
                        row.entry.isDirectory -> viewModel.open(file)
                        else -> menuFor = row
                    }
                },
                onLongClick = { if (marked != null) viewModel.toggle(file) else viewModel.startMarking(file) },
                onMenu = { menuFor = row }
            )
        }
    }

    menuFor?.let { row ->
        val file = row.entry.file
        FileMenu(
            row = row,
            writable = state.writable,
            sizeOf = viewModel::sizeOf,
            onDismiss = { menuFor = null },
            onCopy = { viewModel.take(listOf(file), move = false) },
            onMove = { viewModel.take(listOf(file), move = true) },
            onRename = { renaming = file },
            onUnzip = { viewModel.unzip(file) },
            onSave = { saveToDevice(listOf(file)) },
            onDelete = { deleting = listOf(file) }
        )
    }
    renaming?.let { file ->
        NameDialog(
            title = stringResource(R.string.files_rename),
            confirm = stringResource(R.string.files_rename),
            initial = file.name,
            isDirectory = file.isDirectory,
            taken = state.rows.map { it.entry.file.name },
            onDismiss = { renaming = null }
        ) { viewModel.rename(file, it) }
    }
    if (creating) {
        NameDialog(
            title = stringResource(R.string.files_new_folder),
            confirm = stringResource(R.string.files_create),
            initial = "",
            isDirectory = true,
            taken = state.rows.map { it.entry.file.name },
            onDismiss = { creating = false }
        ) { viewModel.createFolder(it) }
    }
    deleting?.let { files ->
        DestructiveConfirmDialog(
            title = stringResource(R.string.files_delete_title),
            message = files.singleOrNull()?.let { stringResource(R.string.files_delete_one, it.name) }
                ?: stringResource(R.string.files_delete_many, files.size),
            confirmLabel = stringResource(R.string.drive_delete),
            onConfirm = {
                deleting = null
                viewModel.delete(files)
            },
            onDismissRequest = { deleting = null },
            icon = Icons.Rounded.DeleteOutline
        )
    }
    state.question?.let { question ->
        AppAlertDialog(
            onDismissRequest = { viewModel.answer(null) },
            icon = { Icon(Icons.Rounded.ContentCopy, contentDescription = null) },
            title = { Text(stringResource(R.string.files_taken_title)) },
            text = {
                Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Text(
                        text = question.taken.take(NAMES_SHOWN).joinToString("\n") + if (question.taken.size > NAMES_SHOWN) "\n…" else "",
                        fontWeight = FontWeight.SemiBold,
                        color = MaterialTheme.colorScheme.onSurface
                    )
                    Text(stringResource(R.string.files_taken_message))
                }
            },
            dismissButton = {
                Row {
                    TextButton(onClick = { viewModel.answer(null) }) { Text(stringResource(R.string.cancel)) }
                    TextButton(onClick = { viewModel.answer(FileConflict.REPLACE) }) { Text(stringResource(R.string.files_replace)) }
                }
            },
            confirmButton = {
                FilledTonalButton(shape = neonButtonShape(), onClick = { viewModel.answer(FileConflict.KEEP_BOTH) }) {
                    Text(stringResource(R.string.files_keep_both))
                }
            }
        )
    }
    state.work?.let { work ->
        AppAlertDialog(
            // Only the button stops the work, never a touch beside the window.
            onDismissRequest = {},
            icon = { Icon(Icons.Rounded.Folder, contentDescription = null) },
            title = { Text(stringResource(work.title)) },
            text = {
                Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                    val progress = work.progress
                    Text(progress?.name.orEmpty(), maxLines = 1, overflow = TextOverflow.Ellipsis)
                    if (progress != null && progress.total > 0) {
                        LinearProgressIndicator(
                            progress = { (progress.done.toFloat() / progress.total).coerceIn(0f, 1f) },
                            modifier = Modifier.fillMaxWidth()
                        )
                        Text(
                            Formatter.formatFileSize(context, progress.done.coerceAtMost(progress.total)) + " / " +
                                Formatter.formatFileSize(context, progress.total)
                        )
                    } else {
                        LinearProgressIndicator(modifier = Modifier.fillMaxWidth())
                    }
                }
            },
            confirmButton = {
                TextButton(onClick = viewModel::cancelWork) { Text(stringResource(R.string.cancel)) }
            }
        )
    }
}

private const val NAMES_SHOWN = 4

/** The key of the row of buttons in the list. */
private const val BUTTONS = "files-buttons"

/** The top bar and the buttons come before the files in the list. */
private const val ROWS_START = 2

/** How much of the list the buttons cover once they are pinned. */
private fun LazyListState.pinnedHeight(): Int = layoutInfo.visibleItemsInfo.firstOrNull { it.key == BUTTONS }?.size ?: 0

/** A row that a gamepad comes to is shown whole, not under the pinned buttons. */
@Composable
private fun Modifier.keptBelow(pinnedHeight: () -> Int): Modifier {
    val view = remember { BringIntoViewRequester() }
    val scope = rememberCoroutineScope()
    val height = remember { intArrayOf(0) }
    return bringIntoViewRequester(view)
        .onSizeChanged { height[0] = it.height }
        .onFocusChanged {
            if (it.hasFocus) scope.launch { view.bringIntoView(Rect(0f, -pinnedHeight().toFloat(), 1f, height[0].toFloat())) }
        }
}

private enum class Toolbar { ADDING, MARKING, PASTING }

/** A row of the list, or the button with its menu. */
private data class RowPart(val file: File, val menu: Boolean = false)

/** What had the gamepad focus last: a [RowPart] or the label of a button. */
private class FocusMemory {
    private val requesters = HashMap<Any, FocusRequester>()
    var last: Any? = null
    var row = 0
    var page = 0
    var shown: File? = null
    var toolbar = Toolbar.ADDING

    fun requester(key: Any) = requesters.getOrPut(key) { FocusRequester() }

    fun request() {
        val _ = runCatching { last?.let { requesters[it]?.requestFocus() } }
    }
}

private fun Modifier.remembered(focus: FocusMemory, key: Any) = this
    .focusRequester(focus.requester(key))
    .onFocusChanged { if (it.isFocused) focus.last = key }

private fun pathSuffix(path: List<String>) = if (path.isEmpty()) "" else "  ·  " + path.joinToString(" / ")

@Composable
private fun ToolButton(
    icon: ImageVector,
    label: Int,
    focus: FocusMemory,
    enabled: Boolean = true,
    onClick: () -> Unit
) {
    OutlinedButton(onClick = onClick, modifier = Modifier.remembered(focus, label), enabled = enabled, shape = neonButtonShape()) {
        Icon(icon, contentDescription = null, modifier = Modifier.size(18.dp))
        Spacer(Modifier.width(8.dp))
        Text(stringResource(label), maxLines = 1)
    }
}

@Composable
private fun EmptyFolderCard(hint: String?, modifier: Modifier = Modifier) {
    val scheme = MaterialTheme.colorScheme
    Surface(
        modifier = modifier.fillMaxWidth(),
        shape = neonShape(24.dp),
        color = scheme.surface,
        tonalElevation = 1.dp
    ) {
        Column(
            modifier = Modifier.fillMaxWidth().padding(horizontal = 24.dp, vertical = 32.dp),
            horizontalAlignment = Alignment.CenterHorizontally
        ) {
            Box(
                modifier = Modifier
                    .size(76.dp)
                    .clip(neonShape(24.dp))
                    .background(scheme.primary.copy(alpha = 0.12f)),
                contentAlignment = Alignment.Center
            ) {
                Icon(Icons.Rounded.FolderOpen, contentDescription = null, tint = scheme.primary, modifier = Modifier.size(38.dp))
            }
            Text(
                text = stringResource(R.string.files_empty),
                style = MaterialTheme.typography.titleLarge.copy(fontWeight = FontWeight.Bold),
                color = scheme.onSurface,
                textAlign = TextAlign.Center,
                modifier = Modifier.padding(top = 18.dp)
            )
            if (hint != null) {
                Text(
                    text = hint,
                    style = MaterialTheme.typography.bodyMedium,
                    color = scheme.onSurfaceVariant,
                    textAlign = TextAlign.Center,
                    modifier = Modifier.padding(top = 8.dp).widthIn(max = 460.dp)
                )
            }
        }
    }
}

@Composable
private fun FileRowCard(
    row: FileRow,
    /** Null while nothing is being marked. */
    marked: Boolean?,
    focus: FocusMemory,
    onClick: () -> Unit,
    onLongClick: () -> Unit,
    onMenu: () -> Unit,
    modifier: Modifier = Modifier
) {
    val shape = neonShape(16.dp)
    val scheme = MaterialTheme.colorScheme
    Surface(
        modifier = modifier.fillMaxWidth(),
        shape = shape,
        color = if (marked == true) scheme.primaryContainer.copy(alpha = 0.42f) else scheme.surface,
        tonalElevation = 1.dp
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Row(
                modifier = Modifier
                    .remembered(focus, RowPart(row.entry.file))
                    .weight(1f)
                    .focusFrame(shape)
                    .clip(shape)
                    .combinedClickable(role = Role.Button, onClick = onClick, onLongClick = onLongClick)
                    .semantics { if (marked != null) selected = marked }
                    .heightIn(min = 60.dp)
                    .padding(horizontal = 14.dp, vertical = 8.dp),
                verticalAlignment = Alignment.CenterVertically
            ) {
                Icon(iconOf(row), contentDescription = null, tint = scheme.primary, modifier = Modifier.size(26.dp))
                Column(Modifier.weight(1f).padding(horizontal = 14.dp)) {
                    Text(
                        text = row.place?.takeUnless { it.service }?.let { stringResource(it.title) } ?: row.entry.file.name,
                        style = MaterialTheme.typography.titleMedium,
                        color = scheme.onSurface,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis
                    )
                    Text(
                        text = detailsOf(row),
                        style = MaterialTheme.typography.bodySmall,
                        color = scheme.onSurfaceVariant,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                }
                if (marked != null) {
                    Icon(
                        if (marked) Icons.Rounded.CheckBox else Icons.Rounded.CheckBoxOutlineBlank,
                        contentDescription = null,
                        tint = if (marked) scheme.primary else scheme.onSurfaceVariant
                    )
                }
            }
            if (marked == null) {
                IconButton(onClick = onMenu, modifier = Modifier.remembered(focus, RowPart(row.entry.file, menu = true))) {
                    Icon(Icons.Rounded.MoreVert, contentDescription = stringResource(R.string.files_actions), tint = scheme.onSurfaceVariant)
                }
            }
        }
    }
}

@Composable
private fun detailsOf(row: FileRow): String {
    val entry = row.entry
    val amount = if (entry.isDirectory) {
        stringResource(R.string.files_items, entry.children)
    } else {
        Formatter.formatFileSize(LocalContext.current, entry.size)
    }
    // The app's service folders go by their own names, with what they are below.
    val name = row.place?.let { if (it.service) stringResource(it.title) else entry.file.name }
    return listOfNotNull(name, amount, dateOf(entry).takeIf { !entry.isDirectory }).joinToString("  ·  ")
}

private fun dateOf(entry: AppFileEntry): String =
    DateFormat.getDateTimeInstance(DateFormat.MEDIUM, DateFormat.SHORT).format(Date(entry.modified))

private fun iconOf(row: FileRow): ImageVector {
    if (row.entry.isDirectory) return row.place?.icon ?: Icons.Rounded.Folder
    return when (row.entry.file.extension.lowercase()) {
        "zip", "7z", "rar" -> Icons.Rounded.FolderZip
        "png", "jpg", "jpeg", "webp", "dds", "bmp" -> Icons.Rounded.Image
        "txt", "log", "ini", "json", "pnach", "yaml", "yml", "xml", "cht" -> Icons.Rounded.Description
        else -> Icons.AutoMirrored.Rounded.InsertDriveFile
    }
}

@Composable
private fun FileMenu(
    row: FileRow,
    writable: Boolean,
    sizeOf: suspend (File) -> Long,
    onDismiss: () -> Unit,
    onCopy: () -> Unit,
    onMove: () -> Unit,
    onRename: () -> Unit,
    onUnzip: () -> Unit,
    onSave: () -> Unit,
    onDelete: () -> Unit
) {
    val entry = row.entry
    val context = LocalContext.current
    val size by produceState(if (entry.isDirectory) null else entry.size, entry) { value = sizeOf(entry.file) }
    AppAlertDialog(
        onDismissRequest = onDismiss,
        icon = { Icon(iconOf(row), contentDescription = null) },
        title = { Text(row.place?.let { stringResource(it.title) } ?: entry.file.name, maxLines = 3, overflow = TextOverflow.Ellipsis) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Text(
                    text = listOfNotNull(size?.let { Formatter.formatFileSize(context, it) } ?: "…", dateOf(entry)).joinToString("  ·  "),
                    style = MaterialTheme.typography.bodyMedium
                )
                if (!row.changeable) {
                    Text(stringResource(R.string.files_fixed_note), style = MaterialTheme.typography.bodyMedium)
                }
                Spacer(Modifier.size(2.dp))
                MenuRow(Icons.Rounded.ContentCopy, R.string.files_copy, onDismiss, onCopy)
                if (row.changeable) {
                    MenuRow(Icons.AutoMirrored.Rounded.DriveFileMove, R.string.files_move, onDismiss, onMove)
                    MenuRow(Icons.Rounded.Edit, R.string.files_rename, onDismiss, onRename)
                }
                if (writable && !entry.isDirectory && entry.file.extension.equals("zip", ignoreCase = true)) {
                    MenuRow(Icons.Rounded.Unarchive, R.string.files_unzip, onDismiss, onUnzip)
                }
                MenuRow(Icons.Rounded.SaveAlt, R.string.files_save, onDismiss, onSave)
                if (row.changeable) MenuRow(Icons.Rounded.DeleteOutline, R.string.drive_delete, onDismiss, onDelete)
            }
        },
        confirmButton = { TextButton(onClick = onDismiss) { Text(stringResource(R.string.close)) } }
    )
}

@Composable
private fun MenuRow(icon: ImageVector, label: Int, onDismiss: () -> Unit, onClick: () -> Unit) {
    Surface(
        onClick = {
            onDismiss()
            onClick()
        },
        modifier = Modifier.fillMaxWidth(),
        shape = neonShape(14.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.42f)
    ) {
        Row(Modifier.padding(horizontal = 14.dp, vertical = 12.dp), verticalAlignment = Alignment.CenterVertically) {
            Icon(icon, contentDescription = null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(22.dp))
            Text(
                text = stringResource(label),
                style = MaterialTheme.typography.bodyLarge,
                color = MaterialTheme.colorScheme.onSurface,
                modifier = Modifier.padding(start = 14.dp)
            )
        }
    }
}

@Composable
private fun NameDialog(
    title: String,
    confirm: String,
    /** The name to change; empty for something new. */
    initial: String,
    isDirectory: Boolean,
    /** What is already in the folder. */
    taken: List<String>,
    onDismiss: () -> Unit,
    onConfirm: (String) -> Unit
) {
    // The name is marked without its ending, so that typing replaces just that.
    var name by rememberSaveable(initial, stateSaver = TextFieldValue.Saver) {
        val stem = initial.lastIndexOf('.').takeIf { it > 0 && !isDirectory } ?: initial.length
        mutableStateOf(TextFieldValue(initial, TextRange(0, stem)))
    }
    val problem = remember(name.text, taken) {
        val text = name.text.trim()
        when {
            text.isEmpty() || text == initial -> null
            !AppFileStore.isName(text) -> R.string.files_bad_name
            taken.any { it != initial && it.equals(text, ignoreCase = true) } -> R.string.files_name_taken
            else -> null
        }
    }
    val ready = name.text.isNotBlank() && problem == null
    val confirmName = {
        onDismiss()
        onConfirm(name.text)
    }
    val field = remember { FocusRequester() }
    LaunchedEffect(Unit) {
        withFrameNanos { }
        val _ = runCatching { field.requestFocus() }
    }
    AppAlertDialog(
        onDismissRequest = onDismiss,
        icon = { Icon(if (initial.isEmpty()) Icons.Rounded.CreateNewFolder else Icons.Rounded.Edit, contentDescription = null) },
        title = { Text(title) },
        text = {
            Box {
                OutlinedTextField(
                    value = name,
                    onValueChange = { name = it },
                    modifier = Modifier.fillMaxWidth().focusRequester(field),
                    singleLine = true,
                    shape = neonShape(14.dp),
                    label = { Text(stringResource(R.string.files_name)) },
                    isError = problem != null,
                    supportingText = problem?.let { { Text(stringResource(it)) } },
                    keyboardOptions = KeyboardOptions(imeAction = ImeAction.Done),
                    keyboardActions = KeyboardActions(onDone = { if (ready) confirmName() })
                )
            }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text(stringResource(R.string.cancel)) } },
        confirmButton = { TextButton(enabled = ready, onClick = confirmName) { Text(confirm) } }
    )
}
