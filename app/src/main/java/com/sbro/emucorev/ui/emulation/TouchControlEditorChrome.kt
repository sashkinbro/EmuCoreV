// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.emulation

import androidx.compose.foundation.BorderStroke
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.ColorScheme
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.foundation.layout.*
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material.icons.automirrored.rounded.Redo
import androidx.compose.material.icons.automirrored.rounded.Undo
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import com.sbro.emucorev.ui.theme.style.Surface
import com.sbro.emucorev.ui.theme.style.Button
import com.sbro.emucorev.ui.theme.style.OutlinedButton
import com.sbro.emucorev.ui.theme.style.TextButton
import com.sbro.emucorev.ui.common.fadingHorizontalScroll
import androidx.compose.foundation.rememberScrollState
import androidx.compose.runtime.*
import android.widget.Toast
import androidx.activity.compose.LocalActivityResultRegistryOwner
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.ui.platform.LocalContext
import com.sbro.emucorev.ui.common.safeLaunch
import com.sbro.emucorev.ui.common.showNoDocumentPickerMessage
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.R
import com.sbro.emucorev.ui.theme.neon.neonShape

/** The same toolbar / Tune-card hierarchy as EmuCoreX's ControlsEditorScreen. */
@Composable
internal fun TouchControlEditorChrome(
    subtitle: String? = null,
    selectedLabel: String, selectedVisible: Boolean, selectedScalePercent: Int,
    analogMode: TouchAnalogMode?, touchAreaWidthPercent: Int, touchAreaHeightPercent: Int,
    onReset: () -> Unit, onVisibilityToggle: () -> Unit,
    onSizeDecrease: () -> Unit, onSizeIncrease: () -> Unit, onAnalogModeToggle: () -> Unit,
    onTouchAreaWidthDecrease: () -> Unit, onTouchAreaWidthIncrease: () -> Unit,
    onTouchAreaHeightDecrease: () -> Unit, onTouchAreaHeightIncrease: () -> Unit,
    onDone: () -> Unit, showDimensions: Boolean,
    canDuplicate: Boolean, canDelete: Boolean, canCombo: Boolean, canCreate: Boolean,
    showGrid: Boolean, snapToGrid: Boolean,
    onDuplicate: () -> Unit, onDelete: () -> Unit, onCombo: () -> Unit, onCreate: () -> Unit,
    onResetSelected: () -> Unit, onGridToggle: () -> Unit, onSnapToggle: () -> Unit,
    selectedOpacityPercent: Int = 100,
    onOpacityDecrease: () -> Unit = {},
    onOpacityIncrease: () -> Unit = {},
    groupSelected: Boolean = false,
    groupScalePercent: Int = 100,
    onGroupScaleDecrease: () -> Unit = {},
    onGroupScaleIncrease: () -> Unit = {},
    canUndo: Boolean = false,
    canRedo: Boolean = false,
    onUndo: () -> Unit = {},
    onRedo: () -> Unit = {},
    savedLayouts: List<SavedTouchLayout> = emptyList(),
    onSaveLayout: (String) -> Unit = {},
    onApplyLayout: (SavedTouchLayout) -> Unit = {},
    onDeleteLayout: (SavedTouchLayout) -> Unit = {},
    onImportLayout: (SavedTouchLayout) -> Unit = {},
    exportLayoutDocument: (String) -> String = { "" },
    parseLayoutDocument: (String) -> SavedTouchLayout? = { null },
    onDeleteRequest: () -> Unit = onDelete,
    modifier: Modifier = Modifier
) {
    var showAdjust by remember { mutableStateOf(false) }
    var showLayouts by remember { mutableStateOf(false) }
    var showMore by remember { mutableStateOf(false) }
    // The tool panels keep a fixed dark scheme over the game, whatever the app theme is; the menu and
    // My layouts use the app theme, and the accent (title, Done, active tools) is the theme's.
    val appColorScheme = MaterialTheme.colorScheme
    CompositionLocalProvider(LocalEditorAppColorScheme provides appColorScheme) {
    MaterialTheme(colorScheme = touchControlEditorColorScheme()) {
        Column(
            modifier.fillMaxWidth().testTag("controls_editor_panel")
                .padding(top = 6.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            Surface(
                modifier = Modifier.padding(horizontal = 16.dp),
                color = editorAccent().copy(alpha = .9f),
                shape = neonShape(16.dp)
            ) {
                Column(
                    Modifier.padding(horizontal = 18.dp, vertical = 10.dp),
                    horizontalAlignment = Alignment.CenterHorizontally
                ) {
                    Text(
                        text = stringResource(R.string.emulation_controls_editor_title),
                        color = editorOnAccent(),
                        style = MaterialTheme.typography.titleMedium,
                        fontWeight = FontWeight.SemiBold
                    )
                    subtitle?.let {
                        Text(
                            text = it,
                            color = editorOnAccent().copy(alpha = .84f),
                            style = MaterialTheme.typography.labelMedium,
                            maxLines = 1
                        )
                    }
                    Text(
                        text = selectedLabel,
                        color = editorOnAccent().copy(alpha = .84f),
                        style = MaterialTheme.typography.labelMedium,
                        maxLines = 1
                    )
                }
            }
            // EmuCoreX's toolbar: one row that scrolls (with faded edges) on screens too narrow for it.
            val toolbarScroll = rememberScrollState()
            Row(verticalAlignment = Alignment.CenterVertically) {
                // The tools scroll right up to the screen edges (the side padding lives inside the scroll),
                // while Done stays pinned so it never scrolls out of reach.
                Row(
                    modifier = Modifier.weight(1f, fill = false).testTag("controls_editor_toolbar")
                        .fadingHorizontalScroll(toolbarScroll).padding(start = 16.dp, end = 8.dp),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                EditorTool(Icons.AutoMirrored.Rounded.Undo, stringResource(R.string.controls_editor_undo), "undo", onUndo, canUndo)
                EditorTool(Icons.AutoMirrored.Rounded.Redo, stringResource(R.string.controls_editor_redo), "redo", onRedo, canRedo)
                EditorTool(Icons.Rounded.RestartAlt, stringResource(R.string.controls_editor_reset_selected), "reset_selected", onResetSelected)
                if (!groupSelected) {
                    EditorTool(if (selectedVisible) Icons.Rounded.Visibility else Icons.Rounded.VisibilityOff,
                        stringResource(R.string.emulation_controls_editor_visible), "visibility", onVisibilityToggle)
                }
                EditorTool(Icons.Rounded.Add, stringResource(R.string.controls_editor_create_combo), "create_combo", onCreate, canCreate)
                if (!groupSelected) {
                    EditorTool(Icons.Rounded.ContentCopy, stringResource(R.string.controls_editor_duplicate), "duplicate", onDuplicate, canDuplicate)
                }
                EditorTool(Icons.Rounded.Tune, stringResource(R.string.emulation_controls_editor_size), "adjust",
                    { showAdjust = !showAdjust; if (showAdjust) { showLayouts = false; showMore = false } }, active = showAdjust)
                if (analogMode != null) {
                    EditorTool(Icons.Rounded.TouchApp, stringResource(R.string.emulation_controls_editor_touch_area_mode), "analog_mode", onAnalogModeToggle,
                        active = analogMode == TouchAnalogMode.TouchArea)
                }
                EditorTool(Icons.Rounded.GridOn, stringResource(R.string.controls_editor_grid), "grid", onGridToggle, active = showGrid)
                EditorTool(Icons.Rounded.Grid4x4, stringResource(R.string.controls_editor_snap), "snap", onSnapToggle, active = snapToGrid)
                EditorTool(Icons.Rounded.MoreVert, stringResource(R.string.controls_editor_more), "more",
                    { showMore = !showMore; if (showMore) { showAdjust = false; showLayouts = false } }, active = showMore)
                }
                Button(onClick = onDone, modifier = Modifier.padding(end = 16.dp).testTag("controls_editor_done"), shape = neonShape(16.dp),
                    contentPadding = PaddingValues(horizontal = 14.dp, vertical = 10.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = editorAccent(), contentColor = editorOnAccent())) {
                    Text(stringResource(R.string.emulation_controls_editor_done), maxLines = 1)
                }
            }
            if (showMore) {
                // X's "More" menu, drawn in the overlay: a popup window over the game surface is
                // unreliable on some OEM builds, like dialogs.
                AppThemed {
                Surface(color = MaterialTheme.colorScheme.surface, shape = neonShape(16.dp),
                    border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant),
                    modifier = Modifier.padding(horizontal = 16.dp).testTag("controls_editor_more_menu")) {
                    Column(Modifier.widthIn(min = 220.dp, max = 320.dp).padding(vertical = 6.dp)) {
                        MoreMenuItem(Icons.Rounded.Bookmarks, stringResource(R.string.controls_editor_layouts)) {
                            showMore = false
                            showLayouts = true
                        }
                        MoreMenuItem(Icons.Rounded.Refresh, stringResource(R.string.controls_editor_reset_all)) {
                            showMore = false
                            onReset()
                        }
                    }
                }
                }
            }
            if (showMore) {
                // The menu above is the only card while it is open.
            } else if (showLayouts) {
                AppThemed { SavedLayoutsPanel(
                    modifier = Modifier.padding(horizontal = 16.dp),
                    layouts = savedLayouts,
                    onClose = { showLayouts = false },
                    onSave = onSaveLayout,
                    onApply = onApplyLayout,
                    onDelete = onDeleteLayout,
                    onImport = onImportLayout,
                    exportDocument = exportLayoutDocument,
                    parseDocument = parseLayoutDocument
                ) }
            } else if (showAdjust) {
                Surface(modifier = Modifier.padding(horizontal = 16.dp), color = Color(0xFF111827).copy(alpha = .92f), shape = neonShape(16.dp)) {
                    Column(Modifier.widthIn(max = 340.dp).fillMaxWidth().padding(horizontal = 12.dp, vertical = 8.dp),
                        verticalArrangement = Arrangement.spacedBy(8.dp)) {
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            Text(selectedLabel, Modifier.weight(1f), color = Color.White, maxLines = 1,
                                style = MaterialTheme.typography.labelMedium, fontWeight = FontWeight.SemiBold)
                            IconButton(onClick = { showAdjust = false }, modifier = Modifier.size(26.dp).testTag("controls_editor_adjust_close")) {
                                Icon(Icons.Rounded.Close, stringResource(R.string.emulation_controls_editor_done), tint = Color.White)
                            }
                        }
                        if (groupSelected) {
                            EditorStepper(stringResource(R.string.emulation_controls_editor_percent, groupScalePercent),
                                onGroupScaleDecrease, onGroupScaleIncrease,
                                minusEnabled = groupScalePercent > GROUP_SCALE_MIN_PERCENT,
                                plusEnabled = groupScalePercent < GROUP_SCALE_MAX_PERCENT)
                        } else {
                            EditorStepper(stringResource(R.string.emulation_controls_editor_percent, selectedScalePercent),
                                onSizeDecrease, onSizeIncrease, minusEnabled = selectedScalePercent > 35, plusEnabled = selectedScalePercent < 250)
                            if (showDimensions) {
                                EditorStepper(stringResource(R.string.emulation_controls_editor_width) + " $touchAreaWidthPercent%",
                                    onTouchAreaWidthDecrease, onTouchAreaWidthIncrease, minusEnabled = touchAreaWidthPercent > 50, plusEnabled = touchAreaWidthPercent < 300)
                                EditorStepper(stringResource(R.string.emulation_controls_editor_height) + " $touchAreaHeightPercent%",
                                    onTouchAreaHeightDecrease, onTouchAreaHeightIncrease, Modifier.testTag("controls_editor_height_row"),
                                    minusEnabled = touchAreaHeightPercent > 50, plusEnabled = touchAreaHeightPercent < 300)
                            }
                            EditorStepper(stringResource(R.string.controls_editor_opacity_value, selectedOpacityPercent),
                                onOpacityDecrease, onOpacityIncrease,
                                minusEnabled = selectedOpacityPercent > CONTROL_OPACITY_MIN,
                                plusEnabled = selectedOpacityPercent < CONTROL_OPACITY_MAX)
                        }
                    }
                }
            } else if (canCombo) {
                Surface(modifier = Modifier.padding(horizontal = 16.dp), color = Color(0xFF111827).copy(alpha = .82f), shape = neonShape(16.dp)) {
                    Row(Modifier.padding(horizontal = 8.dp, vertical = 6.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        OutlinedButton(onClick = onCombo, modifier = Modifier.testTag("controls_editor_combo"), shape = neonShape(14.dp),
                            colors = editorButtonColors()) { Text(stringResource(R.string.controls_editor_combo)) }
                        if (canDelete) {
                            EditorTool(Icons.Rounded.Delete, stringResource(R.string.controls_editor_delete), "delete", onDeleteRequest)
                        }
                    }
                }
            }
        }
    }
    }
}

@Composable
private fun editorButtonColors(active: Boolean = false) = ButtonDefaults.outlinedButtonColors(
    containerColor = if (active) editorAccent() else Color.White.copy(alpha = .08f),
    contentColor = if (active) editorOnAccent() else Color.White, disabledContentColor = Color.White.copy(alpha = .38f)
)

private val LocalEditorAppColorScheme = staticCompositionLocalOf<ColorScheme?> { null }

/** Menus and My layouts are app UI: they take the app theme, not the editor's fixed dark scheme. */
@Composable
private fun AppThemed(content: @Composable () -> Unit) {
    val scheme = LocalEditorAppColorScheme.current ?: MaterialTheme.colorScheme
    MaterialTheme(colorScheme = scheme, typography = MaterialTheme.typography, shapes = MaterialTheme.shapes) {
        CompositionLocalProvider(LocalContentColor provides scheme.onSurface, content = content)
    }
}

@Composable
private fun editorAccent(): Color = LocalEditorAppColorScheme.current?.primary ?: Color(0xFF3565FF)

@Composable
private fun editorOnAccent(): Color = LocalEditorAppColorScheme.current?.onPrimary ?: Color.White

@Composable
private fun MoreMenuItem(icon: ImageVector, label: String, onClick: () -> Unit) {
    TextButton(
        onClick = onClick,
        modifier = Modifier.fillMaxWidth(),
        shape = neonShape(12.dp),
        contentPadding = PaddingValues(horizontal = 14.dp, vertical = 10.dp),
        colors = ButtonDefaults.textButtonColors(contentColor = MaterialTheme.colorScheme.onSurface)
    ) {
        Icon(icon, contentDescription = null, modifier = Modifier.size(20.dp))
        Spacer(Modifier.width(12.dp))
        Text(label, Modifier.weight(1f), maxLines = 1, style = MaterialTheme.typography.bodyMedium)
    }
}

/**
 * EmuCoreX's "My layouts" (TouchLayoutsDialog), drawn inside the overlay: no dialog window over the
 * game surface. Save the current layout under a name, apply a saved one (undoable), delete one with
 * a second tap, and import or export a layout file where the host activity can open documents
 * (the editor in Settings; the in-game activity has no result registry).
 */
@Composable
private fun SavedLayoutsPanel(
    modifier: Modifier = Modifier,
    layouts: List<SavedTouchLayout>,
    onClose: () -> Unit,
    onSave: (String) -> Unit,
    onApply: (SavedTouchLayout) -> Unit,
    onDelete: (SavedTouchLayout) -> Unit,
    onImport: (SavedTouchLayout) -> Unit,
    exportDocument: (String) -> String,
    parseDocument: (String) -> SavedTouchLayout?
) {
    var armedDelete by remember { mutableStateOf<String?>(null) }
    var name by remember { mutableStateOf("") }
    val full = layouts.size >= MAX_SAVED_LAYOUTS
    val canUseFiles = LocalActivityResultRegistryOwner.current != null
    Surface(modifier = modifier, color = MaterialTheme.colorScheme.surface, shape = neonShape(16.dp),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant)) {
        Column(
            Modifier.widthIn(max = 420.dp).fillMaxWidth().padding(horizontal = 12.dp, vertical = 8.dp)
                .testTag("controls_editor_layouts_panel"),
            verticalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(stringResource(R.string.controls_editor_layouts), Modifier.weight(1f), color = MaterialTheme.colorScheme.onSurface, maxLines = 1,
                    style = MaterialTheme.typography.labelLarge, fontWeight = FontWeight.SemiBold)
                IconButton(onClick = onClose, modifier = Modifier.size(28.dp)) {
                    Icon(Icons.Rounded.Close, stringResource(R.string.emulation_controls_editor_done), tint = MaterialTheme.colorScheme.onSurfaceVariant)
                }
            }
            // The name and Save stay at the top: on a short landscape phone the editor chrome is
            // capped in height, and the list below scrolls instead of pushing them out of reach.
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedTextField(
                    value = name,
                    onValueChange = { name = it.take(MAX_LAYOUT_NAME_LENGTH) },
                    singleLine = true,
                    enabled = !full,
                    modifier = Modifier.weight(1f).testTag("controls_editor_layout_name"),
                    shape = neonShape(14.dp),
                    textStyle = MaterialTheme.typography.bodyMedium,
                    placeholder = { Text(stringResource(R.string.controls_editor_layout_name), maxLines = 1) }
                )
                Button(onClick = { onSave(name.trim()); name = "" }, enabled = !full, shape = neonShape(14.dp),
                    modifier = Modifier.testTag("controls_editor_layout_save"),
                    contentPadding = PaddingValues(horizontal = 12.dp, vertical = 8.dp),
                    colors = ButtonDefaults.buttonColors()) {
                    Text(stringResource(R.string.controls_editor_layout_save), maxLines = 1)
                }
            }
            Column(
                Modifier.weight(1f, fill = false).verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(4.dp)
            ) {
                Text(stringResource(R.string.controls_editor_layouts_hint), color = MaterialTheme.colorScheme.onSurfaceVariant,
                    style = MaterialTheme.typography.bodySmall)
                if (full) {
                    Text(stringResource(R.string.controls_editor_layouts_full, MAX_SAVED_LAYOUTS), color = MaterialTheme.colorScheme.onSurfaceVariant,
                        style = MaterialTheme.typography.bodySmall)
                }
                if (layouts.isEmpty()) {
                    Text(stringResource(R.string.controls_editor_layouts_empty), color = MaterialTheme.colorScheme.onSurfaceVariant,
                        style = MaterialTheme.typography.bodySmall)
                }
                if (armedDelete != null) {
                    Text(stringResource(R.string.controls_editor_layout_delete_confirm), color = MaterialTheme.colorScheme.error,
                        style = MaterialTheme.typography.labelSmall)
                }
                layouts.forEach { layout ->
                    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        Text(layout.name, Modifier.weight(1f), color = MaterialTheme.colorScheme.onSurface, maxLines = 1,
                            style = MaterialTheme.typography.bodyMedium)
                        OutlinedButton(onClick = { armedDelete = null; onApply(layout) }, shape = neonShape(14.dp),
                            contentPadding = PaddingValues(horizontal = 10.dp, vertical = 4.dp), colors = ButtonDefaults.outlinedButtonColors()) {
                            Text(stringResource(R.string.controls_editor_layout_apply), maxLines = 1)
                        }
                        val armed = armedDelete == layout.id
                        IconButton(
                            onClick = { if (armed) { armedDelete = null; onDelete(layout) } else armedDelete = layout.id },
                            modifier = Modifier.size(32.dp)
                        ) {
                            Icon(Icons.Rounded.Delete,
                                stringResource(if (armed) R.string.controls_editor_layout_delete_confirm else R.string.controls_editor_layout_delete),
                                tint = if (armed) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant)
                        }
                    }
                }
                if (canUseFiles) {
                    LayoutFileActions(name = name, onImport = onImport, exportDocument = exportDocument, parseDocument = parseDocument)
                }
            }
        }
    }
}

@Composable
private fun LayoutFileActions(
    name: String,
    onImport: (SavedTouchLayout) -> Unit,
    exportDocument: (String) -> String,
    parseDocument: (String) -> SavedTouchLayout?
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val exportedMessage = stringResource(R.string.controls_editor_layout_exported)
    val invalidMessage = stringResource(R.string.controls_editor_layout_invalid)
    val defaultName = stringResource(R.string.controls_editor_layouts)
    fun toast(message: String) = Toast.makeText(context, message, Toast.LENGTH_SHORT).show()
    val exportLauncher = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/json")) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        val document = exportDocument(name.trim().ifBlank { defaultName })
        scope.launch {
            val written = withContext(Dispatchers.IO) {
                runCatching {
                    context.contentResolver.openOutputStream(uri, "wt")?.use { it.write(document.toByteArray(Charsets.UTF_8)) } != null
                }.getOrDefault(false)
            }
            toast(if (written) exportedMessage else invalidMessage)
        }
    }
    val importLauncher = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        scope.launch {
            val layout = withContext(Dispatchers.IO) {
                runCatching {
                    context.contentResolver.openInputStream(uri)?.use { stream ->
                        // A layout file is a few KB; anything far larger is not one.
                        val bytes = stream.readBytes()
                        if (bytes.size > MAX_LAYOUT_FILE_BYTES) null else parseDocument(String(bytes, Charsets.UTF_8))
                    }
                }.getOrNull()
            }
            if (layout == null) toast(invalidMessage) else onImport(layout)
        }
    }
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.padding(top = 4.dp)) {
        OutlinedButton(
            onClick = { importLauncher.safeLaunch(arrayOf("application/json", "application/octet-stream", "text/plain")) { context.showNoDocumentPickerMessage() } },
            shape = neonShape(14.dp), colors = ButtonDefaults.outlinedButtonColors(), contentPadding = PaddingValues(horizontal = 12.dp, vertical = 6.dp)
        ) {
            Icon(Icons.Rounded.FileOpen, contentDescription = null, modifier = Modifier.size(18.dp))
            Spacer(Modifier.width(6.dp))
            Text(stringResource(R.string.controls_editor_layout_import), maxLines = 1)
        }
        OutlinedButton(
            onClick = {
                val fileName = name.trim().ifBlank { "emucorev-touch-layout" }.replace(Regex("[^A-Za-z0-9._-]+"), "_")
                exportLauncher.safeLaunch("$fileName.json") { context.showNoDocumentPickerMessage() }
            },
            shape = neonShape(14.dp), colors = ButtonDefaults.outlinedButtonColors(), contentPadding = PaddingValues(horizontal = 12.dp, vertical = 6.dp)
        ) {
            Icon(Icons.Rounded.Save, contentDescription = null, modifier = Modifier.size(18.dp))
            Spacer(Modifier.width(6.dp))
            Text(stringResource(R.string.controls_editor_layout_export), maxLines = 1)
        }
    }
}

private const val MAX_LAYOUT_FILE_BYTES = 512 * 1024
private const val MAX_LAYOUT_NAME_LENGTH = 40

@Composable
private fun EditorTool(icon: ImageVector, label: String, tag: String, onClick: () -> Unit, enabled: Boolean = true, active: Boolean = false) {
    OutlinedButton(onClick = onClick, enabled = enabled, modifier = Modifier.testTag("controls_editor_$tag"),
        shape = neonShape(16.dp), contentPadding = PaddingValues(horizontal = 12.dp, vertical = 8.dp), colors = editorButtonColors(active)) {
        Icon(icon, contentDescription = label, modifier = Modifier.size(22.dp))
    }
}

@Composable
private fun EditorStepper(value: String, onMinus: () -> Unit, onPlus: () -> Unit, modifier: Modifier = Modifier,
                          minusEnabled: Boolean = true, plusEnabled: Boolean = true) {
    Row(modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        OutlinedButton(onClick = onMinus, enabled = minusEnabled, shape = neonShape(14.dp), colors = editorButtonColors(),
            contentPadding = PaddingValues(horizontal = 12.dp, vertical = 6.dp)) {
            Icon(Icons.Rounded.Remove, contentDescription = "−", modifier = Modifier.size(16.dp))
        }
        Text(value, Modifier.weight(1f).padding(horizontal = 8.dp), color = Color.White,
            style = MaterialTheme.typography.labelMedium, fontWeight = FontWeight.SemiBold, textAlign = androidx.compose.ui.text.style.TextAlign.Center)
        OutlinedButton(onClick = onPlus, enabled = plusEnabled, shape = neonShape(14.dp), colors = editorButtonColors(),
            contentPadding = PaddingValues(horizontal = 12.dp, vertical = 6.dp)) {
            Icon(Icons.Rounded.Add, contentDescription = "+", modifier = Modifier.size(16.dp))
        }
    }
}

private fun touchControlEditorColorScheme() = androidx.compose.material3.darkColorScheme(
    primary = Color(0xFF7C9BFF),
    onPrimary = Color.White,
    primaryContainer = Color(0xFF3565FF),
    onPrimaryContainer = Color.White,
    secondary = Color(0xFF9DB3FF),
    onSecondary = Color(0xFF0D1424),
    secondaryContainer = Color(0xFF3565FF),
    onSecondaryContainer = Color.White,
    tertiary = Color(0xFF86D7FF),
    onTertiary = Color(0xFF0D1424),
    background = Color(0xFF0D1424),
    onBackground = Color.White,
    surface = Color(0xFF111827),
    onSurface = Color.White,
    surfaceVariant = Color(0xFF1E293B),
    onSurfaceVariant = Color.White.copy(alpha = 0.74f),
    surfaceContainerLowest = Color(0xFF0A101C),
    surfaceContainerLow = Color(0xFF0F1626),
    surfaceContainer = Color(0xFF141C2E),
    surfaceContainerHigh = Color(0xFF1A2338),
    surfaceContainerHighest = Color(0xFF212B42),
    outline = Color.White.copy(alpha = 0.34f)
)
