// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.settings

import com.sbro.emucorev.ui.common.helpAside
import com.sbro.emucorev.ui.common.HelpAside
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.focus.FocusRequester
import com.sbro.emucorev.ui.common.tvFocusGroup
import com.sbro.emucorev.ui.common.tvChosen
import com.sbro.emucorev.ui.common.tvBackToTabs
import com.sbro.emucorev.ui.common.sliderHelp
import com.sbro.emucorev.ui.common.sliderCardFocus
import com.sbro.emucorev.ui.common.nameFocus
import com.sbro.emucorev.ui.common.followSelected
import com.sbro.emucorev.ui.common.SliderFocus
import com.sbro.emucorev.ui.common.ProvideGamepadShoulderActions
import com.sbro.emucorev.tv.TvPageStart
import com.sbro.emucorev.ui.common.NameAndChoices
import com.sbro.emucorev.ui.common.fadingHorizontalScroll
import com.sbro.emucorev.ui.common.FadingLazyRow
import com.sbro.emucorev.ui.common.safeLaunch
import com.sbro.emucorev.ui.common.showNoDocumentPickerMessage
import com.sbro.emucorev.ui.emulation.rememberSecondaryDisplay
import androidx.compose.material.icons.rounded.OndemandVideo
import com.sbro.emucorev.ui.theme.style.HeaderSurface
import com.sbro.emucorev.ui.theme.style.themedTitleCase
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.ui.platform.LocalWindowInfo
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.Spacer
import androidx.compose.ui.draw.clip
import com.sbro.emucorev.ui.common.controllerFocus
import com.sbro.emucorev.ui.theme.neon.neonButtonShape
import com.sbro.emucorev.ui.theme.neon.neonChipShape
import com.sbro.emucorev.ui.theme.neon.neonAccentColor
import com.sbro.emucorev.ui.theme.neon.neonCornerAccent
import android.net.Uri
import android.widget.Toast
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.annotation.StringRes
import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.SizeTransform
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.slideInHorizontally
import androidx.compose.animation.slideOutHorizontally
import androidx.compose.animation.togetherWith
import androidx.compose.foundation.ExperimentalFoundationApi
import com.sbro.emucorev.ui.common.StickyTabHeader
import com.sbro.emucorev.ui.common.stickyTabTopInset
import com.sbro.emucorev.ui.common.rememberStickyTabHeaderPinned
import com.sbro.emucorev.ui.common.gamepadFocusableCard
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.gestures.animateScrollBy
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
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsIgnoringVisibility
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.rememberScrollState
import com.sbro.emucorev.ui.theme.neon.neonShape

import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.VolumeUp
import androidx.compose.material.icons.rounded.CameraAlt
import androidx.compose.material.icons.rounded.Gamepad
import androidx.compose.material.icons.rounded.GraphicEq
import androidx.compose.material.icons.rounded.Info
import androidx.compose.material.icons.rounded.Memory
import androidx.compose.material.icons.rounded.MoreVert
import androidx.compose.material.icons.rounded.Palette
import androidx.compose.material.icons.rounded.Restore
import androidx.compose.material.icons.rounded.SettingsSuggest
import androidx.compose.material.icons.rounded.Storage
import androidx.compose.material.icons.rounded.Star
import androidx.compose.material.icons.rounded.SystemUpdateAlt
import androidx.compose.material.icons.rounded.Tune
import androidx.compose.material.icons.rounded.Vibration
import com.sbro.emucorev.ui.common.AppAlertDialog as AlertDialog
import com.sbro.emucorev.ui.theme.style.Button
import com.sbro.emucorev.ui.theme.style.DropdownMenu
import com.sbro.emucorev.ui.theme.style.DropdownMenuItem
import com.sbro.emucorev.ui.theme.style.FilterChip
import androidx.compose.material3.FilterChipDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import com.sbro.emucorev.ui.theme.style.Surface
import com.sbro.emucorev.ui.theme.style.Switch
import androidx.compose.material3.Text
import com.sbro.emucorev.ui.theme.style.TextButton
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.viewmodel.compose.viewModel
import com.sbro.emucorev.R
import com.sbro.emucorev.core.VitaCoreConfig
import com.sbro.emucorev.ui.common.NavigationBackButton
import com.sbro.emucorev.ui.common.TitleWithHelp
import com.sbro.emucorev.ui.common.horizontalBleed
import com.sbro.emucorev.ui.common.rememberDebouncedClick
import com.sbro.emucorev.ui.theme.CardContentPadding
import com.sbro.emucorev.ui.theme.ScreenHorizontalPadding
import com.sbro.emucorev.ui.common.FadingLazyColumn

// Follows the dialog: screen padding on screens, 0 inside AppAlertDialog (which already pads its content).
internal val SettingsRowHorizontalPadding: androidx.compose.ui.unit.Dp
    @Composable get() = com.sbro.emucorev.ui.common.LocalSettingItemInset.current
internal val LocalSettingsItemIcon = staticCompositionLocalOf { Icons.Rounded.Tune }

private val SettingsRowInnerHorizontalPadding = 14.dp
private val SettingsRowInnerVerticalPadding = 10.dp

enum class SettingsTab(@param:StringRes val titleRes: Int, val icon: ImageVector) {
    General(R.string.settings_tab_general, Icons.Rounded.Tune),
    Customization(R.string.settings_tab_customization, Icons.Rounded.Palette),
    Graphics(R.string.settings_tab_graphics, Icons.Rounded.GraphicEq),
    Audio(R.string.settings_tab_audio, Icons.AutoMirrored.Rounded.VolumeUp),
    Overlay(R.string.settings_tab_overlay, Icons.Rounded.Vibration),
    Controls(R.string.settings_tab_controls, Icons.Rounded.Gamepad),
    Camera(R.string.settings_tab_camera, Icons.Rounded.CameraAlt),
    System(R.string.settings_tab_system, Icons.Rounded.Memory),
    Advanced(R.string.settings_tab_advanced, Icons.Rounded.SettingsSuggest),
    Storage(R.string.settings_tab_storage, Icons.Rounded.Storage),
    DualScreen(R.string.settings_dual_screen_tab, Icons.Rounded.OndemandVideo),
    Updates(R.string.settings_tab_updates, Icons.Rounded.SystemUpdateAlt),
    Pro(R.string.settings_pro_tab, Icons.Rounded.Star),
    About(R.string.settings_tab_about, Icons.Rounded.Info),
}

@OptIn(ExperimentalLayoutApi::class, ExperimentalFoundationApi::class)
@Composable
fun SettingsScreen(
    initialTab: SettingsTab = SettingsTab.General,
    onBackClick: () -> Unit,
    onOpenLanguageSettings: () -> Unit,
    onOpenVitaLanguageSettings: () -> Unit = {},
    onOpenFileManager: () -> Unit = {},
    onOpenGpuDriverSettings: () -> Unit = {},
    onOpenDiscord: () -> Unit = {},
    onOpenTouchLayoutEditor: () -> Unit = {},
    viewModel: SettingsViewModel = viewModel()
) {
    val context = LocalContext.current
    val uiState by viewModel.uiState.collectAsState()
    val defaults = remember { VitaCoreConfig() }
    val secondaryDisplay = rememberSecondaryDisplay()
    var selectedTab by rememberSaveable(initialTab) { mutableStateOf(initialTab) }
    LaunchedEffect(secondaryDisplay != null, selectedTab) {
        if (secondaryDisplay == null && selectedTab == SettingsTab.DualScreen) selectedTab = SettingsTab.General
    }
    val tabs = remember(secondaryDisplay != null) {
        SettingsTab.entries.filter { it != SettingsTab.DualScreen || secondaryDisplay != null }
    }
    val tabFocus = remember { FocusRequester() }
    TvPageStart { tabFocus.requestFocus() }
    fun step(by: Int) {
        selectedTab = tabs[(tabs.indexOf(selectedTab).coerceAtLeast(0) + by + tabs.size) % tabs.size]
    }
    ProvideGamepadShoulderActions(onPrevious = { step(-1) }, onNext = { step(1) })
    DisposableEffect(viewModel) {
        onDispose { viewModel.stopTrophyPreview() }
    }
    LaunchedEffect(selectedTab) {
        if (selectedTab != SettingsTab.Audio) viewModel.stopTrophyPreview()
    }
    val topInset = WindowInsets.statusBarsIgnoringVisibility.asPaddingValues().calculateTopPadding()
    val stickyInset = stickyTabTopInset()
    val screenListState = rememberLazyListState()
    val tabsPinned = rememberStickyTabHeaderPinned(screenListState, "pinned-tabs")
    val backupCreatedMessage = stringResource(R.string.settings_backup_created)
    val backupFailedMessage = stringResource(R.string.settings_backup_failed)
    val restoreCompletedMessage = stringResource(R.string.settings_backup_restored)
    val restoreFailedMessage = stringResource(R.string.settings_backup_restore_failed)

    val backupPicker = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/json")) { uri: Uri? ->
        uri ?: return@rememberLauncherForActivityResult
        viewModel.exportSettingsBackup(uri) { result ->
            Toast.makeText(
                context,
                if (result.isSuccess) backupCreatedMessage else backupFailedMessage,
                Toast.LENGTH_SHORT
            ).show()
        }
    }
    val restorePicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        uri ?: return@rememberLauncherForActivityResult
        viewModel.restoreSettingsBackup(uri) { result ->
            Toast.makeText(
                context,
                if (result.isSuccess) restoreCompletedMessage else restoreFailedMessage,
                Toast.LENGTH_SHORT
            ).show()
        }
    }
    val trophySoundPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        uri?.let(viewModel::selectTrophyCustomSound)
    }
    val createBackupClick = rememberDebouncedClick { backupPicker.safeLaunch("emucorev-settings-backup.json") { context.showNoDocumentPickerMessage() } }
    val backClick = rememberDebouncedClick(onClick = onBackClick)
    val resetSettingsClick = rememberDebouncedClick(onClick = viewModel::resetCoreSettingsToDefaults)
    var showResetDialog by rememberSaveable { mutableStateOf(false) }
    var showRestoreBackupDialog by rememberSaveable { mutableStateOf(false) }

    var measuredContentWidthPx by remember { mutableIntStateOf(0) }
    val windowInfo = LocalWindowInfo.current
    val density = LocalDensity.current
    val libraryContentWidthDp = with(density) {
        (measuredContentWidthPx.takeIf { it > 0 } ?: windowInfo.containerSize.width).toDp().value
    }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .onSizeChanged { measuredContentWidthPx = it.width }
            .background(MaterialTheme.colorScheme.background)
    ) {
        FadingLazyColumn(
            state = screenListState,
            modifier = Modifier
                .fillMaxSize()
                .navigationBarsPadding()
                .padding(top = stickyInset)
        ) {
            item(key = "settings-top-bar") {
                SettingsCompactTopBar(
                    title = stringResource(R.string.settings_title),
                    subtitle = stringResource(selectedTab.titleRes),
                    topInset = (topInset - stickyInset).coerceAtLeast(0.dp),
                    onBackClick = backClick,
                    onResetSettingsClick = { showResetDialog = true }
                )
            }
            stickyHeader(key = "pinned-tabs") {
                StickyTabHeader(showDivider = tabsPinned) {
                    SettingsTabRow(
                        tabs = tabs,
                        selectedTab = selectedTab,
                        selectedTabFocusRequester = tabFocus,
                        onSelected = { selectedTab = it }
                    )
                }
            }
            item(key = "settings-content") {
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(top = 12.dp, bottom = 110.dp),
                    verticalArrangement = Arrangement.spacedBy(18.dp)
                ) {
                    AnimatedContent(
                        targetState = selectedTab,
                        transitionSpec = {
                            val forward = targetState.ordinal > initialState.ordinal
                            val direction = if (forward) 1 else -1
                            (
                                fadeIn(animationSpec = tween(160)) +
                                    slideInHorizontally(
                                        animationSpec = tween(240),
                                        initialOffsetX = { width -> (width * 0.08f * direction).toInt() }
                                    )
                                ).togetherWith(
                                fadeOut(animationSpec = tween(120)) +
                                    slideOutHorizontally(
                                        animationSpec = tween(200),
                                        targetOffsetX = { width -> -(width * 0.05f * direction).toInt() }
                                    )
                            ).using(SizeTransform(clip = false))
                        },
                        label = "settings-tab-content"
                    ) { targetTab ->
                        Column(
                            modifier = Modifier.fillMaxWidth(),
                            verticalArrangement = Arrangement.spacedBy(18.dp)
                        ) {
                            SettingsTabContent(
                                secondaryDisplay = secondaryDisplay,
                                selectedTab = targetTab,
                                uiState = uiState,
                                defaults = defaults,
                                viewModel = viewModel,
                                onOpenLanguageSettings = onOpenLanguageSettings,
                                onOpenVitaLanguageSettings = onOpenVitaLanguageSettings,
                                onOpenFileManager = onOpenFileManager,
                                onOpenGpuDriverSettings = onOpenGpuDriverSettings,
                                onOpenDiscord = onOpenDiscord,
                                createBackupClick = createBackupClick,
                                restoreBackupClick = { showRestoreBackupDialog = true },
                                onOpenTrophySoundPicker = { trophySoundPicker.safeLaunch(arrayOf("audio/*")) { context.showNoDocumentPickerMessage() } },
                                onOpenTouchLayoutEditor = onOpenTouchLayoutEditor,
                                libraryContentWidthDp = libraryContentWidthDp,
                                onOpenProTab = { selectedTab = SettingsTab.Pro }
                            )
                        }
                    }
                }
            }
        }

        if (showResetDialog) {
            com.sbro.emucorev.ui.common.DestructiveConfirmDialog(
                title = stringResource(R.string.settings_reset_defaults_title),
                message = stringResource(R.string.settings_reset_defaults_message),
                confirmLabel = stringResource(R.string.settings_reset_defaults_confirm),
                onConfirm = {
                    showResetDialog = false
                    resetSettingsClick()
                },
                onDismissRequest = { showResetDialog = false }
            )
        }

        if (showRestoreBackupDialog) {
            AlertDialog(
                onDismissRequest = { showRestoreBackupDialog = false },
                icon = {
                    Icon(
                        imageVector = Icons.Rounded.Restore,
                        contentDescription = null
                    )
                },
                title = { Text(stringResource(R.string.settings_backup_restore_title)) },
                text = { Text(stringResource(R.string.settings_backup_restore_message)) },
                confirmButton = {
                    Button(
                        shape = neonButtonShape(),
                        onClick = {
                            showRestoreBackupDialog = false
                            restorePicker.safeLaunch(arrayOf("application/json", "text/json", "*/*")) { context.showNoDocumentPickerMessage() }
                        }
                    ) {
                        Text(stringResource(R.string.settings_backup_restore_confirm))
                    }
                },
                dismissButton = {
                    TextButton(onClick = { showRestoreBackupDialog = false }) {
                        Text(stringResource(R.string.settings_updates_cancel))
                    }
                }
            )
        }
    }
}

fun settingsTabFromRoute(value: String?): SettingsTab {
    return SettingsTab.entries.firstOrNull { it.name.equals(value, ignoreCase = true) } ?: SettingsTab.General
}

@Composable
private fun SettingsCompactTopBar(
    title: String,
    subtitle: String,
    topInset: androidx.compose.ui.unit.Dp,
    onBackClick: () -> Unit,
    onResetSettingsClick: () -> Unit
) {
    var menuExpanded by remember { mutableStateOf(false) }

    HeaderSurface(
        modifier = Modifier
            .fillMaxWidth()
            .padding(
                start = ScreenHorizontalPadding,
                end = ScreenHorizontalPadding,
                top = topInset,
                bottom = 4.dp
            ),
        shape = neonShape(24.dp),
        color = MaterialTheme.colorScheme.surface.copy(alpha = 0.78f),
        tonalElevation = 1.dp,
        shadowElevation = 0.dp,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.62f))
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 10.dp, vertical = 8.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            NavigationBackButton(
                onClick = onBackClick,
                contentColor = MaterialTheme.colorScheme.onSurface
            )
            Column(
                modifier = Modifier
                    .weight(1f)
                    .padding(start = 14.dp, end = 8.dp)
            ) {
                Text(
                    text = themedTitleCase(title),
                    style = MaterialTheme.typography.titleLarge.copy(fontWeight = FontWeight.Bold),
                    color = MaterialTheme.colorScheme.onSurface,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                Text(
                    text = subtitle,
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
            }
            Box {
                SettingsHeaderIconButton(onClick = { menuExpanded = true }) {
                    Icon(
                        imageVector = Icons.Rounded.MoreVert,
                        contentDescription = stringResource(R.string.settings_options_content_description),
                        modifier = Modifier.size(20.dp)
                    )
                }
                DropdownMenu(
                    expanded = menuExpanded,
                    onDismissRequest = { menuExpanded = false }
                ) {
                    DropdownMenuItem(
                        text = { Text(stringResource(R.string.settings_reset_defaults_menu)) },
                        leadingIcon = {
                            Icon(
                                imageVector = Icons.Rounded.Restore,
                                contentDescription = null
                            )
                        },
                        onClick = {
                            menuExpanded = false
                            onResetSettingsClick()
                        }
                    )
                }
            }
        }
    }
}

@Composable
private fun SettingsHeaderIconButton(
    onClick: () -> Unit,
    content: @Composable () -> Unit
) {
    Surface(
        modifier = (Modifier.size(40.dp)).controllerFocus(shape = neonShape(14.dp)),
        shape = neonShape(14.dp),
        color = androidx.compose.ui.graphics.Color.Transparent,
        contentColor = MaterialTheme.colorScheme.onSurface,
        tonalElevation = 0.dp,
        shadowElevation = 0.dp,
        onClick = rememberDebouncedClick(onClick = onClick)
    ) {
        Box(
            modifier = Modifier.fillMaxSize(),
            contentAlignment = Alignment.Center
        ) {
            content()
        }
    }
}

@Composable
private fun SettingsTabRow(
    tabs: List<SettingsTab>,
    selectedTab: SettingsTab,
    selectedTabFocusRequester: FocusRequester,
    onSelected: (SettingsTab) -> Unit
) {
    val listState = rememberLazyListState()
    LaunchedEffect(selectedTab) {
        val selectedIndex = tabs.indexOf(selectedTab).coerceAtLeast(0)
        var selectedItem = listState.layoutInfo.visibleItemsInfo
            .firstOrNull { it.index == selectedIndex }
        if (selectedItem == null) {
            listState.scrollToItem(selectedIndex)
            withFrameNanos { }
            selectedItem = listState.layoutInfo.visibleItemsInfo
                .firstOrNull { it.index == selectedIndex }
        }

        selectedItem?.let { item ->
            val layoutInfo = listState.layoutInfo
            val delta = centeredTabScrollDelta(
                itemOffset = item.offset,
                itemSize = item.size,
                viewportStart = layoutInfo.viewportStartOffset,
                viewportEnd = layoutInfo.viewportEndOffset
            )
            if (kotlin.math.abs(delta) > 1f) {
                listState.animateScrollBy(delta)
            }
        }
    }
    FadingLazyRow(
        state = listState,
        modifier = Modifier
            .fillMaxWidth()
            .tvFocusGroup()
            .followSelected(selectedTab, selectedTabFocusRequester)
            .tvBackToTabs(selectedTabFocusRequester)
            .padding(vertical = 6.dp),
        contentPadding = PaddingValues(horizontal = ScreenHorizontalPadding),
        horizontalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        items(items = tabs, key = { it.name }) { tab ->
            FilterChip(
                modifier = if (selectedTab == tab) Modifier.tvChosen(true).focusRequester(selectedTabFocusRequester) else Modifier,
                shape = neonChipShape(),
                selected = selectedTab == tab,
                onClick = { onSelected(tab) },
                colors = com.sbro.emucorev.ui.common.premiumFilterChipColors(),
                label = { Text(stringResource(tab.titleRes)) },
                leadingIcon = {
                    Icon(
                        imageVector = tab.icon,
                        contentDescription = null,
                        modifier = Modifier.size(16.dp)
                    )
                }
            )
        }
    }
}





@OptIn(ExperimentalFoundationApi::class)
@Composable
fun SettingToggleRow(
    title: String,
    description: String,
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit,
    onResetDefault: () -> Unit,
    enabled: Boolean = true,
    icon: ImageVector = LocalSettingsItemIcon.current
) {
    val aside = remember { HelpAside() }
    val context = LocalContext.current
    val resetToastMessage = stringResource(R.string.settings_reset_toast, title)
    val interactionSource = remember { androidx.compose.foundation.interaction.MutableInteractionSource() }

    Surface(
        modifier = Modifier
            .fillMaxWidth()
            .helpAside(aside, true)
            .padding(horizontal = SettingsRowHorizontalPadding)
            .neonCornerAccent(
                accent = neonAccentColor(title.hashCode().mod(3)),
                markSize = 9.dp
            )
            .gamepadFocusableCard(enabled = enabled, shape = neonShape(18.dp), interactionSource = interactionSource, addFocusTarget = false, showIdleBorder = false)
            .combinedClickable(
                interactionSource = interactionSource,
                indication = null,
                enabled = enabled,
                onClick = { if (enabled) onCheckedChange(!checked) },
                onLongClick = {
                    if (enabled) {
                        onResetDefault()
                        Toast.makeText(context, resetToastMessage, Toast.LENGTH_SHORT).show()
                    }
                }
            ),
        shape = neonShape(18.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.22f),
        tonalElevation = 0.dp,
        shadowElevation = 0.dp,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f))
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = SettingsRowInnerHorizontalPadding, vertical = SettingsRowInnerVerticalPadding),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Box(
                modifier = Modifier
                    .size(38.dp)
                    .clip(neonShape(12.dp))
                    .background(MaterialTheme.colorScheme.primary.copy(alpha = if (enabled) 0.1f else 0.05f)),
                contentAlignment = Alignment.Center
            ) {
                Icon(
                    imageVector = icon,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.primary.copy(alpha = if (enabled) 1f else 0.5f),
                    modifier = Modifier.size(20.dp)
                )
            }
            Spacer(Modifier.width(14.dp))
            Column(
                modifier = Modifier
                    .weight(1f)
                    .padding(end = 16.dp)
            ) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(8.dp)
                ) {
                    TitleWithHelp(
                        text = title,
                        helpText = description,
                        focusRequester = aside.button,
                        returnFocusRequester = aside.row,
                        onResetToDefault = onResetDefault,
                        style = MaterialTheme.typography.bodyLarge,
                        color = if (enabled) MaterialTheme.colorScheme.onSurface else MaterialTheme.colorScheme.onSurface.copy(alpha = 0.5f),
                        modifier = Modifier.weight(1f)
                    )
                }
                Text(
                    text = description.substringBefore("\n\n"),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = if (enabled) 1f else 0.5f),
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis
                )
            }
            Switch(
                checked = checked,
                onCheckedChange = null,
                enabled = enabled,
                modifier = Modifier.padding(end = 2.dp)
            )
        }
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
fun SettingChoiceRow(
    title: String,
    description: String,
    onResetDefault: () -> Unit,
    content: @Composable androidx.compose.foundation.layout.RowScope.() -> Unit
) {
    val context = LocalContext.current
    val resetToastMessage = stringResource(R.string.settings_reset_toast, title)
    val interactionSource = remember { androidx.compose.foundation.interaction.MutableInteractionSource() }

    NameAndChoices(8.dp) {
        Row(
            modifier = Modifier
                .padding(horizontal = SettingsRowHorizontalPadding)
                .nameFocus(description)
                .combinedClickable(
                    interactionSource = interactionSource,
                    indication = null,
                    onClick = {},
                    onLongClick = {
                        onResetDefault()
                        Toast.makeText(context, resetToastMessage, Toast.LENGTH_SHORT).show()
                    }
                ),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            TitleWithHelp(
                text = title,
                helpText = description,
                onResetToDefault = onResetDefault,
                style = MaterialTheme.typography.titleMedium.copy(fontWeight = FontWeight.Medium),
                color = MaterialTheme.colorScheme.onSurface,
                modifier = Modifier.weight(1f)
            )
        }
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .tvFocusGroup()
                .horizontalBleed(CardContentPadding)
                .fadingHorizontalScroll(rememberScrollState())
                .padding(horizontal = CardContentPadding + SettingsRowHorizontalPadding),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            content = content
        )
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
fun SettingSliderRow(
    title: String,
    description: String,
    valueText: String,
    onResetDefault: () -> Unit,
    slider: @Composable () -> Unit
) {
    val context = LocalContext.current
    val resetToastMessage = stringResource(R.string.settings_reset_toast, title)
    val interactionSource = remember { androidx.compose.foundation.interaction.MutableInteractionSource() }
    val sliderFocus = remember { SliderFocus() }

    Column(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = SettingsRowHorizontalPadding, vertical = 8.dp)
            .sliderCardFocus(sliderFocus)
            .combinedClickable(
                interactionSource = interactionSource,
                indication = null,
                onClick = {},
                onLongClick = {
                    onResetDefault()
                    Toast.makeText(context, resetToastMessage, Toast.LENGTH_SHORT).show()
                }
            )
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Column(modifier = Modifier.weight(1f)) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(8.dp)
                ) {
                    TitleWithHelp(
                        text = title,
                        helpText = description,
                        onResetToDefault = onResetDefault,
                        style = MaterialTheme.typography.bodyLarge,
                        color = MaterialTheme.colorScheme.onSurface,
                        modifier = Modifier.weight(1f).sliderHelp(sliderFocus)
                    )
                }
                Text(
                    text = valueText,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.primary,
                    fontWeight = FontWeight.Medium
                )
            }
        }
        Box(modifier = Modifier.padding(top = 4.dp)) {
            slider()
        }
    }
}
