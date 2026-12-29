// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.saves

import androidx.compose.material.icons.rounded.MoreVert
import com.sbro.emucorev.core.LocalTvUiEnvironment
import com.sbro.emucorev.ui.common.AppMenuItem
import com.sbro.emucorev.ui.common.AppMenuDivider
import androidx.compose.material.icons.rounded.Restore
import com.sbro.emucorev.ui.common.AppMenu
import com.sbro.emucorev.ui.common.EmptyStateCard
import com.sbro.emucorev.ui.common.safeLaunch
import com.sbro.emucorev.ui.common.showNoDocumentPickerMessage
import com.sbro.emucorev.ui.theme.neon.neonButtonShape
import android.net.Uri
import android.widget.Toast
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.expandVertically
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.shrinkVertically
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsIgnoringVisibility
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import com.sbro.emucorev.ui.theme.neon.neonShape

import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.DeleteOutline
import androidx.compose.material.icons.rounded.Delete
import androidx.compose.material.icons.rounded.FolderOpen
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material.icons.rounded.Save
import androidx.compose.material.icons.rounded.Search
import com.sbro.emucorev.ui.common.AppAlertDialog as AlertDialog
import com.sbro.emucorev.ui.theme.style.Button
import androidx.compose.material3.Icon
import com.sbro.emucorev.ui.theme.style.CircularProgressIndicator
import com.sbro.emucorev.ui.theme.style.IconButton
import androidx.compose.material3.MaterialTheme
import com.sbro.emucorev.ui.theme.style.LinearProgressIndicator
import com.sbro.emucorev.ui.theme.style.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import com.sbro.emucorev.ui.theme.style.Surface
import androidx.compose.material3.Text
import com.sbro.emucorev.ui.theme.style.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.viewmodel.compose.viewModel
import com.sbro.emucorev.R
import com.sbro.emucorev.data.SaveDataBulkImportResult
import com.sbro.emucorev.data.SaveDataImportResult
import com.sbro.emucorev.data.VitaSaveDataEntry
import com.sbro.emucorev.ui.common.LocalImage
import com.sbro.emucorev.ui.common.GameCoverArt
import com.sbro.emucorev.ui.common.ScreenTopBar
import com.sbro.emucorev.ui.common.PremiumLoadingAnimation
import com.sbro.emucorev.ui.common.rememberDebouncedClick
import com.sbro.emucorev.ui.theme.CardContentPadding
import com.sbro.emucorev.ui.theme.ScreenContentBottomPadding
import com.sbro.emucorev.ui.theme.ScreenHorizontalPadding
import java.text.SimpleDateFormat
import java.text.DateFormat
import java.util.Date
import java.util.Locale
import com.sbro.emucorev.ui.common.FadingLazyColumn

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun SaveDataScreen(
    focusTitleId: String?,
    onBackClick: () -> Unit,
    viewModel: SaveDataViewModel = viewModel()
) {
    val context = LocalContext.current
    val uiState by viewModel.uiState.collectAsState()
    val topInset = WindowInsets.statusBarsIgnoringVisibility.asPaddingValues().calculateTopPadding()
    val backClick = rememberDebouncedClick(onClick = onBackClick)
    var searchExpanded by rememberSaveable { mutableStateOf(false) }
    var pendingExportSaveId by rememberSaveable { mutableStateOf<String?>(null) }
    var pendingImportSaveId by rememberSaveable { mutableStateOf<String?>(null) }
    var pendingRestoreAllUri by rememberSaveable { mutableStateOf<String?>(null) }
    var deleteSave by remember { mutableStateOf<VitaSaveDataEntry?>(null) }

    val exportSuccess = stringResource(R.string.save_manager_export_success)
    val exportFailed = stringResource(R.string.save_manager_export_failed)
    val bulkExportSuccess = stringResource(R.string.save_manager_backup_all_success)
    val bulkExportFailed = stringResource(R.string.save_manager_backup_all_failed)
    val bulkRestoreFailed = stringResource(R.string.save_manager_restore_all_failed)
    val deleteFailed = stringResource(R.string.save_manager_delete_failed)
    val importSuccessTemplate = stringResource(R.string.save_manager_import_success, "%s")
    val importFailed = stringResource(R.string.save_manager_import_failed)
    val importEmpty = stringResource(R.string.save_manager_import_empty)
    val importUnsafe = stringResource(R.string.save_manager_import_unsafe)
    val importUnknownTarget = stringResource(R.string.save_manager_import_unknown_target)

    val bulkExportLauncher = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/zip")) { uri: Uri? ->
        if (uri != null) {
            viewModel.exportAllSaves(uri) { result ->
                val message = result.fold(
                    onSuccess = { count -> bulkExportSuccess.format(count) },
                    onFailure = { error -> error.message ?: bulkExportFailed }
                )
                Toast.makeText(context, message, Toast.LENGTH_LONG).show()
            }
        }
    }
    val bulkRestoreLauncher = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        pendingRestoreAllUri = uri?.toString()
    }
    val exportLauncher = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/zip")) { uri: Uri? ->
        val saveId = pendingExportSaveId
        pendingExportSaveId = null
        if (uri != null && saveId != null) {
            viewModel.exportSave(saveId, uri) { result ->
                Toast.makeText(context, if (result.isSuccess) exportSuccess else exportFailed, Toast.LENGTH_SHORT).show()
            }
        }
    }
    val importLauncher = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        val targetSaveId = pendingImportSaveId
        pendingImportSaveId = null
        if (uri != null) {
            viewModel.importSave(uri, targetSaveId) { result ->
                val message = when (result) {
                    is SaveDataImportResult.Success -> importSuccessTemplate.format(result.saveId)
                    SaveDataImportResult.EmptyArchive -> importEmpty
                    SaveDataImportResult.UnsafeArchive -> importUnsafe
                    SaveDataImportResult.UnknownTarget -> importUnknownTarget
                    is SaveDataImportResult.Failure -> result.error.message ?: importFailed
                }
                Toast.makeText(context, message, Toast.LENGTH_LONG).show()
            }
        }
    }
    fun restoreAllFromPendingUri() {
        val uri = pendingRestoreAllUri?.let(Uri::parse) ?: return
        pendingRestoreAllUri = null
        viewModel.restoreAllSaves(uri) { result ->
            val message = when (result) {
                is SaveDataBulkImportResult.Success -> context.getString(
                    R.string.save_manager_restore_all_success,
                    result.restoredCount
                )
                SaveDataBulkImportResult.EmptyArchive -> importEmpty
                SaveDataBulkImportResult.UnsafeArchive -> importUnsafe
                is SaveDataBulkImportResult.Failure -> result.error.message ?: bulkRestoreFailed
            }
            Toast.makeText(context, message, Toast.LENGTH_LONG).show()
        }
    }

    LaunchedEffect(focusTitleId) {
        viewModel.refresh(focusTitleId)
    }

    val television = LocalTvUiEnvironment.current.enabled
    val canBackUp = !uiState.bulkBusy && !uiState.isLoading && uiState.totalSaveCount > 0
    val backUpAll = {
        val timestamp = SimpleDateFormat("yyyyMMdd-HHmm", Locale.US).format(Date())
        bulkExportLauncher.safeLaunch("emucorev-saves-$timestamp.zip") { context.showNoDocumentPickerMessage() }
    }
    val restoreAll = {
        bulkRestoreLauncher.safeLaunch(arrayOf("application/zip", "application/octet-stream", "*/*")) { context.showNoDocumentPickerMessage() }
    }

    FadingLazyColumn(
        modifier = Modifier
            .fillMaxSize()
            .background(MaterialTheme.colorScheme.background)
            .navigationBarsPadding(),
        contentPadding = PaddingValues(
            start = ScreenHorizontalPadding,
            end = ScreenHorizontalPadding,
            top = topInset,
            bottom = ScreenContentBottomPadding
        ),
        verticalArrangement = Arrangement.spacedBy(14.dp)
    ) {
        item {
            Column {
                val importArchive = {
                    pendingImportSaveId = uiState.focusTarget?.saveId
                    importLauncher.safeLaunch(arrayOf("application/zip", "application/octet-stream", "*/*")) { context.showNoDocumentPickerMessage() }
                }
                SaveManagerHeader(
                    searchExpanded = searchExpanded,
                    onBackClick = backClick,
                    onSearchClick = {
                        if (searchExpanded) {
                            viewModel.updateQuery("")
                        }
                        searchExpanded = !searchExpanded
                    },
                    onRefreshClick = { viewModel.refresh(focusTitleId) },
                    onImportClick = importArchive.takeIf { television },
                    menu = {
                        if (!television) {
                            if (uiState.bulkBusy) CircularProgressIndicator(Modifier.padding(horizontal = 4.dp).size(20.dp), strokeWidth = 2.dp)
                            SaveManagerMenu(
                                onImport = importArchive,
                                canBackUp = canBackUp,
                                canRestore = !uiState.bulkBusy,
                                onBackUp = backUpAll,
                                onRestore = restoreAll
                            )
                        }
                    }
                )
                AnimatedVisibility(
                    visible = searchExpanded,
                    enter = fadeIn() + expandVertically(),
                    exit = fadeOut() + shrinkVertically()
                ) {
                    OutlinedTextField(
                        value = uiState.query,
                        onValueChange = viewModel::updateQuery,
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(top = 14.dp),
                        placeholder = { Text(stringResource(R.string.save_manager_search_hint)) },
                        singleLine = true,
                        shape = neonShape(20.dp),
                        colors = OutlinedTextFieldDefaults.colors(
                            focusedBorderColor = MaterialTheme.colorScheme.primary.copy(alpha = 0.5f),
                            unfocusedBorderColor = MaterialTheme.colorScheme.outline.copy(alpha = 0.55f),
                            focusedContainerColor = MaterialTheme.colorScheme.surface,
                            unfocusedContainerColor = MaterialTheme.colorScheme.surface
                        )
                    )
                }
            }
        }
        // On a phone both are in the menu of the bar.
        if (television) item {
            SaveBackupCard(
                busy = uiState.bulkBusy,
                exportEnabled = canBackUp,
                restoreEnabled = !uiState.bulkBusy,
                onBackupAll = backUpAll,
                onRestoreAll = restoreAll
            )
        }
        if (uiState.isLoading) {
            item {
                Box(
                    modifier = Modifier
                        .fillMaxWidth()
                        .heightIn(min = 360.dp),
                    contentAlignment = Alignment.Center
                ) {
                    PremiumLoadingAnimation(size = 64.dp)
                }
            }
        } else if (uiState.saves.isEmpty()) {
            item {
                EmptyStateCard(
                    icon = Icons.Rounded.Save,
                    title = uiState.focusTarget?.title?.let { stringResource(R.string.save_manager_empty_game_title, it) }
                        ?: stringResource(R.string.save_manager_empty_title),
                    text = stringResource(
                        if (uiState.focusTarget != null) R.string.save_manager_empty_game_body else R.string.save_manager_empty_body
                    )
                ) {
                    Button(
                        shape = neonButtonShape(),
                        modifier = Modifier.fillMaxWidth(),
                        onClick = {
                            pendingImportSaveId = uiState.focusTarget?.saveId
                            importLauncher.safeLaunch(arrayOf("application/zip", "application/octet-stream", "*/*")) { context.showNoDocumentPickerMessage() }
                        }
                    ) {
                        Icon(Icons.Rounded.FolderOpen, contentDescription = null)
                        Text(stringResource(R.string.save_manager_import), modifier = Modifier.padding(start = 8.dp))
                    }
                }
            }
        } else {
            items(uiState.saves, key = { it.saveId }) { save ->
                SaveDataCard(
                    save = save,
                    busy = uiState.busySaveId == save.saveId,
                    onExport = {
                        pendingExportSaveId = save.saveId
                        exportLauncher.safeLaunch("${save.saveId}-save.zip") { context.showNoDocumentPickerMessage() }
                    },
                    onImport = {
                        pendingImportSaveId = save.saveId
                        importLauncher.safeLaunch(arrayOf("application/zip", "application/octet-stream", "*/*")) { context.showNoDocumentPickerMessage() }
                    },
                    onDelete = { deleteSave = save }
                )
            }
        }
    }

    if (pendingRestoreAllUri != null) {
        AlertDialog(
            onDismissRequest = { pendingRestoreAllUri = null },
            title = { Text(stringResource(R.string.save_manager_restore_all_confirm_title)) },
            text = { Text(stringResource(R.string.save_manager_restore_all_confirm_body)) },
            confirmButton = {
                TextButton(onClick = { restoreAllFromPendingUri() }) {
                    Text(stringResource(R.string.save_manager_restore_all_confirm))
                }
            },
            dismissButton = {
                TextButton(onClick = { pendingRestoreAllUri = null }) {
                    Text(stringResource(R.string.settings_updates_cancel))
                }
            }
        )
    }

    val targetDeleteSave = deleteSave
    if (targetDeleteSave != null) {
        com.sbro.emucorev.ui.common.DestructiveConfirmDialog(
            title = stringResource(R.string.save_manager_delete_confirm_title),
            message = stringResource(R.string.save_manager_delete_confirm_body, targetDeleteSave.title),
            confirmLabel = stringResource(R.string.save_manager_delete),
            onConfirm = {
                deleteSave = null
                viewModel.delete(targetDeleteSave.saveId) { deleted ->
                    if (!deleted) {
                        Toast.makeText(context, deleteFailed, Toast.LENGTH_SHORT).show()
                    }
                }
            },
            onDismissRequest = { deleteSave = null },
            icon = androidx.compose.material.icons.Icons.Rounded.DeleteOutline
        )
    }
}

@Composable
private fun SaveBackupCard(
    busy: Boolean,
    exportEnabled: Boolean,
    restoreEnabled: Boolean,
    onBackupAll: () -> Unit,
    onRestoreAll: () -> Unit
) {
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = neonShape(20.dp),
        color = MaterialTheme.colorScheme.surface,
        tonalElevation = 1.dp,
        shadowElevation = 3.dp,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.7f))
    ) {
        Column(
            modifier = Modifier.padding(CardContentPadding),
            verticalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            Text(
                text = stringResource(R.string.save_manager_backup_all_title),
                style = MaterialTheme.typography.titleMedium.copy(fontWeight = FontWeight.Bold),
                color = MaterialTheme.colorScheme.onSurface
            )
            Text(
                text = stringResource(R.string.save_manager_backup_all_body),
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
            if (busy) {
                LinearProgressIndicator(modifier = Modifier.fillMaxWidth())
            }
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(10.dp)
            ) {
                Button(
                    shape = neonButtonShape(),
                    onClick = onBackupAll,
                    enabled = exportEnabled,
                    modifier = Modifier.weight(1f)
                ) {
                    Icon(Icons.Rounded.Save, contentDescription = null)
                    Text(stringResource(R.string.save_manager_backup_all), modifier = Modifier.padding(start = 8.dp))
                }
                OutlinedButton(
                    shape = neonButtonShape(),
                    onClick = onRestoreAll,
                    enabled = restoreEnabled,
                    modifier = Modifier.weight(1f)
                ) {
                    Icon(Icons.Rounded.FolderOpen, contentDescription = null)
                    Text(stringResource(R.string.save_manager_restore_all), modifier = Modifier.padding(start = 8.dp))
                }
            }
        }
    }
}

@Composable
private fun SaveManagerHeader(
    searchExpanded: Boolean,
    onBackClick: () -> Unit,
    onSearchClick: () -> Unit,
    onRefreshClick: () -> Unit,
    /** Only for a TV: on a phone it is in the menu, to leave the title its room. */
    onImportClick: (() -> Unit)?,
    menu: @Composable () -> Unit
) {
    ScreenTopBar(
        title = stringResource(R.string.save_manager_title),
        onBackClick = onBackClick,
        actions = {
            IconButton(onClick = onSearchClick) {
                Icon(
                    imageVector = if (searchExpanded) Icons.Rounded.Close else Icons.Rounded.Search,
                    contentDescription = stringResource(R.string.save_manager_search_hint)
                )
            }
            IconButton(onClick = onRefreshClick) {
                Icon(Icons.Rounded.Refresh, contentDescription = stringResource(R.string.library_refresh))
            }
            if (onImportClick != null) IconButton(onClick = onImportClick) {
                Icon(Icons.Rounded.FolderOpen, contentDescription = stringResource(R.string.save_manager_import))
            }
            menu()
        }
    )
}

@Composable
private fun SaveManagerMenu(
    onImport: () -> Unit,
    canBackUp: Boolean,
    canRestore: Boolean,
    onBackUp: () -> Unit,
    onRestore: () -> Unit
) {
    var open by remember { mutableStateOf(false) }
    Box {
        IconButton(onClick = { open = true }) {
            Icon(Icons.Rounded.MoreVert, contentDescription = stringResource(R.string.settings_more_options))
        }
        AppMenu(expanded = open, onDismissRequest = { open = false }) {
            AppMenuItem(
                text = stringResource(R.string.save_manager_import), icon = Icons.Rounded.FolderOpen,
                onClick = { open = false; onImport() }
            )
            AppMenuDivider()
            AppMenuItem(
                text = stringResource(R.string.save_manager_backup_all), icon = Icons.Rounded.Save, enabled = canBackUp,
                onClick = { open = false; onBackUp() }
            )
            AppMenuItem(
                text = stringResource(R.string.save_manager_restore_all), icon = Icons.Rounded.Restore, enabled = canRestore,
                onClick = { open = false; onRestore() }
            )
        }
    }
}

@Composable
private fun SaveDataCard(
    save: VitaSaveDataEntry,
    busy: Boolean,
    onExport: () -> Unit,
    onImport: () -> Unit,
    onDelete: () -> Unit
) {
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = neonShape(20.dp),
        color = MaterialTheme.colorScheme.surface,
        tonalElevation = 1.dp,
        shadowElevation = 3.dp,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.7f))
    ) {
        Column(
            modifier = Modifier.padding(CardContentPadding),
            verticalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            Row(
                horizontalArrangement = Arrangement.spacedBy(14.dp),
                verticalAlignment = Alignment.Top
            ) {
                Surface(
                    modifier = Modifier.size(width = (64f * 2f / 3f).dp, height = 64.dp),
                    shape = androidx.compose.ui.graphics.RectangleShape,
                    color = androidx.compose.ui.graphics.Color.Transparent
                ) {
                    GameCoverArt(
                        titleId = save.titleId,
                        fallbackIconPath = save.iconPath,
                        contentDescription = save.title,
                        fallbackTitle = save.title,
                        modifier = Modifier.fillMaxSize()
                    )
                }
                Column(modifier = Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    Text(
                        text = save.title,
                        style = MaterialTheme.typography.titleMedium.copy(fontWeight = FontWeight.Bold),
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis
                    )
                    Text(
                        text = save.saveId,
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.primary
                    )
                    Text(
                        text = "${formatSaveSize(save.sizeBytes)} • ${formatSaveDate(save.updatedAtMillis)}",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                    if (!save.installed) {
                        Text(
                            text = stringResource(R.string.save_manager_orphan_save),
                            style = MaterialTheme.typography.labelMedium,
                            color = MaterialTheme.colorScheme.error
                        )
                    }
                }
            }
            if (busy) {
                LinearProgressIndicator(modifier = Modifier.fillMaxWidth())
            }
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(10.dp)
            ) {
                Button(
                    shape = neonButtonShape(),
                    onClick = onExport,
                    enabled = !busy,
                    modifier = Modifier.weight(1f)
                ) {
                    Icon(Icons.Rounded.Save, contentDescription = null)
                    Text(stringResource(R.string.save_manager_export), modifier = Modifier.padding(start = 8.dp))
                }
                OutlinedButton(
                    shape = neonButtonShape(),
                    onClick = onImport,
                    enabled = !busy,
                    modifier = Modifier.weight(1f)
                ) {
                    Icon(Icons.Rounded.FolderOpen, contentDescription = null)
                    Text(stringResource(R.string.save_manager_import), modifier = Modifier.padding(start = 8.dp))
                }
            }
            OutlinedButton(
                shape = neonButtonShape(),
                onClick = onDelete,
                enabled = !busy,
                modifier = Modifier.fillMaxWidth()
            ) {
                Icon(Icons.Rounded.Delete, contentDescription = null)
                Text(stringResource(R.string.save_manager_delete), modifier = Modifier.padding(start = 8.dp))
            }
        }
    }
}

private fun formatSaveSize(bytes: Long): String {
    val kb = 1024.0
    val mb = kb * 1024.0
    val gb = mb * 1024.0
    return when {
        bytes >= gb -> String.format(Locale.US, "%.1f GB", bytes / gb)
        bytes >= mb -> String.format(Locale.US, "%.1f MB", bytes / mb)
        bytes >= kb -> String.format(Locale.US, "%.0f KB", bytes / kb)
        else -> "$bytes B"
    }
}

private fun formatSaveDate(millis: Long): String =
    DateFormat.getDateTimeInstance(DateFormat.MEDIUM, DateFormat.SHORT).format(Date(millis))
