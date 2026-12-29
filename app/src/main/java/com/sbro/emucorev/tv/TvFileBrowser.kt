// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.tv

import android.content.Context
import android.net.Uri
import android.text.format.Formatter
import androidx.compose.foundation.background
import androidx.compose.foundation.basicMarquee
import androidx.compose.foundation.clickable
import androidx.compose.foundation.focusGroup
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.ArrowBack
import androidx.compose.material.icons.automirrored.rounded.InsertDriveFile
import androidx.compose.material.icons.automirrored.rounded.OpenInNew
import androidx.compose.material.icons.rounded.Album
import androidx.compose.material.icons.rounded.CheckCircle
import androidx.compose.material.icons.rounded.Delete
import androidx.compose.material.icons.rounded.Folder
import androidx.compose.material.icons.rounded.FolderOpen
import androidx.compose.material.icons.rounded.FolderZip
import androidx.compose.material.icons.rounded.Image
import androidx.compose.material.icons.rounded.Memory
import androidx.compose.material.icons.rounded.MusicNote
import androidx.compose.material.icons.rounded.Tv
import androidx.compose.material.icons.rounded.Usb
import androidx.compose.material.icons.rounded.Wifi
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.ui.common.AppDialog as Dialog
import androidx.compose.ui.window.DialogProperties
import com.sbro.emucorev.R
import com.sbro.emucorev.ui.common.DestructiveConfirmDialog
import androidx.compose.foundation.BorderStroke
import com.sbro.emucorev.ui.common.focusFrame
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.style.Button
import com.sbro.emucorev.ui.theme.style.IconButton
import com.sbro.emucorev.ui.theme.style.Surface
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

/** One line of the list on the left. */
private sealed interface Place {
    data class Drive(val source: TvFileSource) : Place
    data object Wifi : Place
    data object OtherApp : Place
}

/** The TV's own file browser: the places on the left, what is in the chosen one on the right. */
@Composable
internal fun TvFileBrowser(context: Context, request: TvFileRequest, picker: TvFilePicker) {
    // Back climbs out step by step: folder by folder, then to the places, then out of the browser.
    val back = remember { BackStep() }
    Dialog(
        onDismissRequest = { back.step?.invoke() ?: picker.finish(emptyList()) },
        properties = DialogProperties(usePlatformDefaultWidth = false, decorFitsSystemWindows = false)
    ) {
        val drives by produceState<List<TvFileSource>?>(null) {
            value = withContext(Dispatchers.IO) { TvFileSources.find(context) }
        }
        var offerFileManager by remember { mutableStateOf(false) }
        val places = remember(drives) { drives?.let { places(context, request, it) } }
        val first = remember(places == null) { places?.let { startingPlace(it, request) } }
        var chosen by remember(first) { mutableStateOf(first) }
        val railFocus = remember { FocusRequester() }
        val contentFocus = remember { FocusRequester() }
        val saveFocus = remember { FocusRequester() }

        fun open(place: Place) {
            when (place) {
                Place.OtherApp ->
                    if (TvStorageAccess.isPickerAvailable(context)) {
                        request.onOtherApp?.invoke { if (it.isNotEmpty()) picker.finish(it) }
                    } else {
                        offerFileManager = true
                    }
                else -> { val _ = runCatching { contentFocus.requestFocus() } }
            }
        }

        LaunchedEffect(first) {
            if (first == null) return@LaunchedEffect
            withFrameNanos { }
            // To save, the folder is ready to be taken with one OK.
            val saving = request.mode == TvFileMode.SAVE && runCatching { saveFocus.requestFocus() }.getOrDefault(false)
            if (!saving) { val _ = runCatching { railFocus.requestFocus() } }
        }

        Row(
            Modifier
                .fillMaxSize()
                .background(MaterialTheme.colorScheme.background)
                .background(
                    Brush.linearGradient(
                        listOf(MaterialTheme.colorScheme.primary.copy(alpha = 0.16f), MaterialTheme.colorScheme.background.copy(alpha = 0f))
                    )
                )
                .padding(horizontal = 40.dp, vertical = 28.dp),
            horizontalArrangement = Arrangement.spacedBy(28.dp)
        ) {
            Column(Modifier.width(284.dp).fillMaxHeight(), verticalArrangement = Arrangement.spacedBy(16.dp)) {
                Text(
                    stringResource(request.title()),
                    style = MaterialTheme.typography.headlineSmall.copy(fontWeight = FontWeight.Bold),
                    color = MaterialTheme.colorScheme.onBackground
                )
                Column(
                    Modifier
                        .weight(1f)
                        // Coming back from the files must land on the open place, not on the nearest one.
                        .focusProperties { onEnter = { val _ = runCatching { railFocus.requestFocus() } } }
                        .focusGroup()
                        .verticalScroll(rememberScrollState()),
                    verticalArrangement = Arrangement.spacedBy(10.dp)
                ) {
                    places.orEmpty().forEach { place ->
                        val selectable = place is Place.Drive || place is Place.Wifi
                        PlaceRow(
                            place = place,
                            selected = place == chosen,
                            onClick = { open(place) },
                            modifier = Modifier
                                .then(if (place == chosen) Modifier.focusRequester(railFocus) else Modifier)
                                .onFocusChanged { if (it.isFocused && selectable) chosen = place }
                        )
                    }
                }
            }
            Box(
                Modifier
                    .weight(1f)
                    .fillMaxHeight()
                    .onFocusChanged { back.inContent = it.hasFocus }
                    .focusRequester(contentFocus)
                    .focusGroup()
            ) {
                back.toPlaces = { val _ = runCatching { railFocus.requestFocus() } }
                when (val place = chosen) {
                    is Place.Drive -> DriveContent(place.source, request, back, saveFocus, onChosen = picker::finish)
                    Place.Wifi -> TvWifiContent(drives.orEmpty().filter { it.own }, request, onChosen = picker::finish)
                    else -> Unit
                }
            }
        }

        if (offerFileManager) {
            TvFileManagerPrompt(context, onDismiss = { offerFileManager = false })
        }
    }
}

private class BackStep {
    var inContent = false
    var toPlaces: () -> Unit = {}

    /** Set while a folder is open that has one above it. */
    var up: (() -> Unit)? = null

    val step: (() -> Unit)? get() = if (inContent) up ?: toPlaces else null
}

private fun TvFileRequest.title(): Int = when {
    mode == TvFileMode.MANAGE -> R.string.tv_files_title_manage
    mode == TvFileMode.SAVE -> R.string.tv_files_title_save
    purpose == TvFilePurpose.FIRMWARE -> R.string.tv_files_title_firmware
    mode == TvFileMode.FOLDER -> R.string.tv_files_title_folder
    mode == TvFileMode.FILES -> R.string.tv_files_title_files
    else -> R.string.tv_files_title_file
}

private fun places(context: Context, request: TvFileRequest, drives: List<TvFileSource>): List<Place> = buildList {
    // Nothing can be received while a file is being saved: that is what the saved file is for.
    if (request.mode == TvFileMode.MANAGE) add(Place.Wifi)
    drives.forEach { add(Place.Drive(it)) }
    if (request.mode != TvFileMode.MANAGE && request.mode != TvFileMode.SAVE) add(Place.Wifi)
    if (request.onOtherApp != null) add(Place.OtherApp)
}

/** A whole drive, or the app's folder if it has something to choose; else the way to get files here. */
private fun startingPlace(places: List<Place>, request: TvFileRequest): Place? {
    if (request.mode == TvFileMode.MANAGE) return places.firstOrNull()
    val drives = places.filterIsInstance<Place.Drive>()
    if (request.mode == TvFileMode.SAVE) return drives.firstOrNull { it.source.own } ?: drives.firstOrNull()
    return drives.firstOrNull { !it.source.own }
        ?: drives.firstOrNull { !File(it.source.root, request.purpose.folder).list().isNullOrEmpty() }
        ?: places.firstOrNull { it is Place.Wifi }
}

@Composable
private fun PlaceRow(place: Place, selected: Boolean, onClick: () -> Unit, modifier: Modifier = Modifier) {
    val context = LocalContext.current
    val drive = (place as? Place.Drive)?.source
    val free by produceState<String?>(null, drive) {
        value = drive?.let { withContext(Dispatchers.IO) { Formatter.formatShortFileSize(context, it.root.usableSpace) } }
    }
    val (icon, title, hint) = when (place) {
        is Place.Drive -> Triple(
            if (place.source.drive == null) Icons.Rounded.Tv else Icons.Rounded.Usb,
            when {
                place.source.drive != null -> place.source.drive
                place.source.own -> stringResource(R.string.tv_files_source_app)
                else -> stringResource(R.string.tv_files_source_storage)
            },
            free?.let { stringResource(R.string.tv_files_free, it) }.orEmpty()
        )
        Place.Wifi -> Triple(Icons.Rounded.Wifi, stringResource(R.string.tv_files_source_wifi), stringResource(R.string.tv_files_source_wifi_hint))
        Place.OtherApp -> Triple(Icons.AutoMirrored.Rounded.OpenInNew, stringResource(R.string.tv_files_source_other), stringResource(R.string.tv_files_source_other_hint))
    }
    TvRow(onClick = onClick, modifier = modifier, selected = selected, icon = icon) {
        Column(Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Text(
                hint,
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 2,
                overflow = TextOverflow.Ellipsis
            )
        }
    }
}

/** A line of the browser: an icon and whatever [content] says, framed while it has the focus. */
@Composable
internal fun TvRow(
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    selected: Boolean = false,
    icon: ImageVector,
    content: @Composable RowScope.() -> Unit
) {
    val shape = neonShape(18.dp)
    Surface(
        modifier = modifier
            .fillMaxWidth()
            .focusFrame(shape)
            .clickable(interactionSource = null, indication = null, onClick = onClick),
        shape = shape,
        color = if (selected) MaterialTheme.colorScheme.primary.copy(alpha = 0.18f) else MaterialTheme.colorScheme.surface,
        contentColor = MaterialTheme.colorScheme.onSurface,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.onSurface.copy(alpha = 0.05f))
    ) {
        Row(
            Modifier.heightIn(min = 60.dp).padding(horizontal = 16.dp, vertical = 9.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(14.dp)
        ) {
            Icon(
                icon,
                contentDescription = null,
                tint = if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.size(26.dp)
            )
            content()
        }
    }
}

private class Entry(val file: File, val directory: Boolean, val size: Long, val items: Int)

private fun entries(folder: File): List<Entry> = folder.listFiles().orEmpty()
    .filterNot { it.isHidden || it.name.endsWith(TvTransferStore.PART_SUFFIX) }
    .map { file ->
        val directory = file.isDirectory
        Entry(file, directory, if (directory) 0 else file.length(), if (directory) file.list()?.size ?: 0 else 0)
    }
    .sortedWith(compareBy<Entry> { !it.directory }.thenBy(String.CASE_INSENSITIVE_ORDER) { it.file.name })

@Composable
private fun DriveContent(
    source: TvFileSource,
    request: TvFileRequest,
    back: BackStep,
    actionFocus: FocusRequester,
    onChosen: (List<Uri>) -> Unit
) {
    val context = LocalContext.current
    val start = remember(source) {
        val own = File(source.root, request.purpose.folder)
        if (source.own && request.mode != TvFileMode.MANAGE && own.isDirectory) own else source.root
    }
    var folder by remember(source) { mutableStateOf(start) }
    var cameFrom by remember(source) { mutableStateOf<File?>(null) }
    var refresh by remember { mutableIntStateOf(0) }
    val listing by produceState<Pair<File, List<Entry>>?>(null, folder, refresh) {
        value = folder to withContext(Dispatchers.IO) { entries(folder) }
    }
    val entries = listing?.takeIf { it.first == folder }?.second
    var marked by remember(source) { mutableStateOf(emptySet<File>()) }
    var deleting by remember { mutableStateOf<File?>(null) }
    var inside by remember { mutableStateOf(false) }
    // The row that opened a folder goes away with the old list, and the focus with it.
    var moved by remember(source) { mutableStateOf(false) }
    val list = rememberLazyListState()
    val rowFocus = remember { FocusRequester() }
    val hasAction = request.mode == TvFileMode.FOLDER || request.mode == TvFileMode.FILES || request.mode == TvFileMode.SAVE

    fun up() {
        if (folder == source.root) return back.toPlaces()
        cameFrom = folder
        moved = true
        folder = folder.parentFile ?: source.root
    }

    fun choose(file: File) {
        when {
            request.mode == TvFileMode.MANAGE -> deleting = file
            request.mode == TvFileMode.FILES -> marked = if (file in marked) marked - file else marked + file
            // A file stands for the folder it is in.
            request.mode == TvFileMode.FOLDER ->
                onChosen(listOf(TvFilesProvider.folderUri(context, folder)))
            request.mode != TvFileMode.SAVE -> onChosen(listOf(TvFilesProvider.fileUri(context, file)))
        }
    }

    DisposableEffect(folder, source) {
        back.up = if (folder == source.root || request.mode == TvFileMode.SAVE && folder == start) null else ::up
        onDispose { back.up = null }
    }
    val focusIndex = remember(entries) { entries?.indexOfFirst { it.file == cameFrom }?.coerceAtLeast(0) ?: 0 }
    LaunchedEffect(entries) {
        if (entries == null || !inside && !moved) return@LaunchedEffect
        moved = false
        if (entries.isNotEmpty()) list.scrollToItem(focusIndex)
        withFrameNanos { }
        if (runCatching { rowFocus.requestFocus() }.getOrDefault(false)) return@LaunchedEffect
        if (!hasAction || !runCatching { actionFocus.requestFocus() }.getOrDefault(false)) back.toPlaces()
    }

    Column(
        Modifier.fillMaxSize().onFocusChanged { inside = it.hasFocus },
        verticalArrangement = Arrangement.spacedBy(14.dp)
    ) {
        Row(Modifier.fillMaxWidth().heightIn(min = 48.dp), verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text(
                    place(source, folder),
                    style = MaterialTheme.typography.titleLarge.copy(fontWeight = FontWeight.SemiBold),
                    color = MaterialTheme.colorScheme.onBackground,
                    maxLines = 1,
                    overflow = TextOverflow.StartEllipsis
                )
                val fitting = entries.orEmpty().count { !it.directory && fitsRequest(it.file, request) }
                Text(
                    if (request.mode == TvFileMode.SAVE) request.name.orEmpty() else stringResource(R.string.tv_files_count, fitting),
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
            }
            if (hasAction) {
                Button(
                    enabled = request.mode != TvFileMode.FILES || marked.isNotEmpty(),
                    onClick = {
                        when (request.mode) {
                            TvFileMode.FILES -> onChosen(marked.map { TvFilesProvider.fileUri(context, it) })
                            TvFileMode.SAVE -> onChosen(listOfNotNull(newFile(context, folder, request.name)))
                            else -> onChosen(listOf(TvFilesProvider.folderUri(context, folder)))
                        }
                    },
                    modifier = Modifier.heightIn(min = 48.dp).focusRequester(actionFocus)
                ) {
                    Text(
                        when (request.mode) {
                            TvFileMode.FILES -> stringResource(R.string.tv_files_add, marked.size)
                            TvFileMode.SAVE -> stringResource(R.string.tv_files_save_here)
                            else -> stringResource(R.string.tv_files_use_folder)
                        }
                    )
                }
            }
        }
        if (entries != null && entries.isEmpty()) {
            EmptyFolder(source, folder, saving = request.mode == TvFileMode.SAVE)
        }
        LazyColumn(Modifier.weight(1f), state = list, verticalArrangement = Arrangement.spacedBy(8.dp)) {
            if (folder != source.root) {
                item(key = "up") {
                    TvRow(onClick = ::up, icon = Icons.AutoMirrored.Rounded.ArrowBack, modifier = Modifier
                        .then(if (entries.isNullOrEmpty() && !hasAction) Modifier.focusRequester(rowFocus) else Modifier)) {
                        Text(stringResource(R.string.tv_files_up), style = MaterialTheme.typography.titleMedium)
                    }
                }
            }
            itemsIndexed(entries.orEmpty(), key = { _, entry -> entry.file.path }) { index, entry ->
                val removable = request.mode == TvFileMode.MANAGE && source.own && folder != source.root
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    EntryRow(
                        entry = entry,
                        fits = entry.directory || fitsRequest(entry.file, request),
                        marked = entry.file in marked,
                        onClick = {
                            if (entry.directory) {
                                cameFrom = null
                                moved = true
                                folder = entry.file
                            } else {
                                choose(entry.file)
                            }
                        },
                        modifier = Modifier
                            .weight(1f)
                            .then(if (index == focusIndex) Modifier.focusRequester(rowFocus) else Modifier)
                    )
                    if (removable) {
                        IconButton(onClick = { deleting = entry.file }, modifier = Modifier.size(52.dp)) {
                            Icon(Icons.Rounded.Delete, contentDescription = stringResource(R.string.drive_delete))
                        }
                    }
                }
            }
        }
    }

    deleting?.let { file ->
        DestructiveConfirmDialog(
            title = stringResource(R.string.tv_files_delete_title),
            message = stringResource(R.string.tv_files_delete_message, file.name),
            confirmLabel = stringResource(R.string.drive_delete),
            icon = Icons.Rounded.Delete,
            onConfirm = {
                deleting = null
                file.deleteRecursively()
                refresh++
            },
            onDismissRequest = { deleting = null }
        )
    }
}

/** Creates the file a screen is about to write; null if the folder refuses it. */
private fun newFile(context: Context, folder: File, name: String?): Uri? {
    val file = TvTransferStore.freeName(folder, name?.let(TvTransferStore::cleanName) ?: "EmuCoreV")
    return runCatching { file.createNewFile() }.getOrDefault(false).let { if (it) TvFilesProvider.fileUri(context, file) else null }
}

@Composable
private fun place(source: TvFileSource, folder: File): String {
    val root = source.drive ?: stringResource(if (source.own) R.string.tv_files_source_app else R.string.tv_files_source_storage)
    val inside = folder.toRelativeString(source.root).split(File.separatorChar).filter { it.isNotEmpty() }
    val names = inside.mapIndexed { index, name -> if (source.own && index == 0) ownFolderName(name) else name }
    return (listOf(root) + names).joinToString("  ›  ")
}

@Composable
internal fun ownFolderName(name: String): String = when (name) {
    TvFilePurpose.GAMES.folder -> stringResource(R.string.tv_files_folder_games)
    TvFilePurpose.FIRMWARE.folder -> stringResource(R.string.tv_files_folder_firmware)
    TvFilePurpose.OTHER.folder -> stringResource(R.string.tv_files_folder_other)
    else -> name
}

@Composable
private fun EntryRow(entry: Entry, fits: Boolean, marked: Boolean, onClick: () -> Unit, modifier: Modifier = Modifier) {
    val context = LocalContext.current
    var focused by remember { mutableStateOf(false) }
    TvRow(
        onClick = onClick,
        modifier = modifier.onFocusChanged { focused = it.isFocused }.alpha(if (fits) 1f else 0.55f),
        selected = marked,
        icon = if (marked) Icons.Rounded.CheckCircle else icon(entry)
    ) {
        val inOwnRoot = entry.directory && entry.file.parentFile?.name == TvFileSources.FOLDER
        Text(
            if (inOwnRoot) ownFolderName(entry.file.name) else entry.file.name,
            style = MaterialTheme.typography.titleMedium,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier.weight(1f).then(if (focused) Modifier.basicMarquee() else Modifier)
        )
        Text(
            if (entry.directory) stringResource(R.string.tv_files_count, entry.items) else Formatter.formatShortFileSize(context, entry.size),
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
    }
}

private fun icon(entry: Entry): ImageVector {
    if (entry.directory) return Icons.Rounded.Folder
    val type = TvFilesProvider.mimeType(entry.file)
    return when (entry.file.extension.lowercase()) {
        "iso", "chd", "cso", "zso", "img", "mdf", "acgame" -> Icons.Rounded.Album
        "zip", "7z", "rar", "gz" -> Icons.Rounded.FolderZip
        "rom", "7d", "8g", "ps2" -> Icons.Rounded.Memory
        else -> when {
            type.startsWith("image/") -> Icons.Rounded.Image
            type.startsWith("audio/") -> Icons.Rounded.MusicNote
            else -> Icons.AutoMirrored.Rounded.InsertDriveFile
        }
    }
}

@Composable
private fun EmptyFolder(source: TvFileSource, folder: File, saving: Boolean) {
    TvMessage(
        icon = Icons.Rounded.FolderOpen,
        title = stringResource(R.string.tv_files_empty),
        text = when {
            saving || !source.own -> ""
            source.drive == null -> stringResource(R.string.tv_files_empty_app)
            else -> stringResource(R.string.tv_files_empty_drive, folder.path.substring(folder.path.indexOf("/Android/data/") + 1))
        }
    )
}

@Composable
internal fun TvMessage(icon: ImageVector, title: String, text: String, extra: @Composable ColumnScope.() -> Unit = {}) {
    Column(
        Modifier.fillMaxWidth().padding(top = 28.dp, bottom = 12.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        Icon(icon, contentDescription = null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(52.dp))
        Text(title, style = MaterialTheme.typography.titleLarge, color = MaterialTheme.colorScheme.onBackground)
        if (text.isNotEmpty()) {
            Text(
                text,
                style = MaterialTheme.typography.bodyLarge,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                textAlign = androidx.compose.ui.text.style.TextAlign.Center,
                modifier = Modifier.padding(horizontal = 40.dp)
            )
        }
        Spacer(Modifier.size(2.dp))
        extra()
    }
}

/** The entry of the TV menu for sending files to this TV and clearing out the ones already here. */
@Composable
fun rememberTvFilesMenuItem(): TvMenuItem? {
    val picker = LocalTvFilePicker.current ?: return null
    return TvMenuItem(
        icon = Icons.Rounded.Wifi,
        label = stringResource(R.string.tv_files_drawer),
        onClick = { picker.open(TvFileRequest(TvFileMode.MANAGE) { }) }
    )
}
