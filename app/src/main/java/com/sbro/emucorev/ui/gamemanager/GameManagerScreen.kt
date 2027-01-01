// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.gamemanager

import com.sbro.emucorev.ui.common.frameGenerationLabel
import com.sbro.emucorev.ui.common.ProvideGamepadShoulderActions
import com.sbro.emucorev.ui.settings.settingsBlocks
import com.sbro.emucorev.ui.settings.SettingsBlocksColumn
import com.sbro.emucorev.ui.settings.SettingsBlock
import com.sbro.emucorev.ui.common.rememberTabbedScreen
import com.sbro.emucorev.ui.common.SwipedPages
import com.sbro.emucorev.ui.common.SwipedPageList
import com.sbro.emucorev.ui.common.PagedTabStrip
import com.sbro.emucorev.ui.common.GamePickerButton
import com.sbro.emucorev.ui.common.CollapsingHeaderLayout
import kotlinx.coroutines.CoroutineScope
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.runtime.snapshotFlow
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.Spacer
import androidx.annotation.StringRes
import com.sbro.emucorev.ui.common.helpAside
import com.sbro.emucorev.ui.common.HelpAside
import com.sbro.emucorev.ui.settings.touchSettingsShown
import com.sbro.emucorev.ui.common.tvChosen
import com.sbro.emucorev.core.LocalTvUiEnvironment
import com.sbro.emucorev.ui.common.sliderHelp
import com.sbro.emucorev.ui.common.sliderGroup
import com.sbro.emucorev.ui.common.SliderFocus
import com.sbro.emucorev.ui.common.tvFocusGroup
import com.sbro.emucorev.ui.common.NameAndChoices
import com.sbro.emucorev.core.GameFrameRate
import com.sbro.emucorev.core.GameFrameRateMode
import com.sbro.emucorev.ui.common.GameFrameRateChips
import com.sbro.emucorev.ui.common.GameFrameRateMenuState
import com.sbro.emucorev.ui.common.GameFrameRateUi
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.foundation.interaction.MutableInteractionSource
import com.sbro.emucorev.ui.common.gamepadFocusableCard
import com.sbro.emucorev.ui.common.controllerFocus
import com.sbro.emucorev.ui.theme.neon.neonButtonShape
import com.sbro.emucorev.ui.theme.neon.neonChipShape
import com.sbro.emucorev.ui.common.StickyTabHeader
import com.sbro.emucorev.ui.common.stickyTabTopInset
import com.sbro.emucorev.ui.common.rememberStickyTabHeaderPinned
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.gestures.animateScrollBy
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.ui.draw.clip
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsIgnoringVisibility
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import com.sbro.emucorev.ui.theme.neon.neonShape

import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.RestartAlt
import androidx.compose.material.icons.rounded.SportsEsports
import com.sbro.emucorev.ui.theme.style.FilterChip
import androidx.compose.material3.FilterChipDefaults
import androidx.compose.material3.Icon
import com.sbro.emucorev.ui.theme.style.IconButton
import androidx.compose.material3.MaterialTheme
import com.sbro.emucorev.ui.theme.style.OutlinedButton
import com.sbro.emucorev.ui.common.SyncedSlider
import com.sbro.emucorev.ui.theme.style.Surface
import com.sbro.emucorev.ui.theme.style.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.withFrameNanos
import com.sbro.emucorev.ui.settings.centeredTabScrollDelta
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.viewmodel.compose.viewModel
import com.sbro.emucorev.R
import com.sbro.emucorev.core.FrameLimit
import com.sbro.emucorev.core.DeviceGpuInfoProvider
import com.sbro.emucorev.core.DeviceGpuSnapshot
import com.sbro.emucorev.core.GpuDriverCompatibility
import com.sbro.emucorev.ui.settings.gpuDriverSelectionSummary
import com.sbro.emucorev.core.InstalledGpuDriver
import com.sbro.emucorev.core.VitaCoreConfig
import com.sbro.emucorev.data.InstalledVitaGame
import com.sbro.emucorev.ui.common.LocalImage
import com.sbro.emucorev.ui.common.GameCoverArt
import com.sbro.emucorev.ui.common.PremiumLoadingAnimation
import com.sbro.emucorev.ui.common.ScreenTopBar
import com.sbro.emucorev.ui.common.SectionCard
import com.sbro.emucorev.ui.common.horizontalBleed
import com.sbro.emucorev.ui.common.TitleWithHelp
import com.sbro.emucorev.ui.emulation.TouchControlLayoutRepository
import com.sbro.emucorev.ui.settings.PerGameKeyboardMouseSettingsSection
import com.sbro.emucorev.ui.settings.PerGameGamepadMappingSection
import com.sbro.emucorev.ui.settings.GamepadStickTuningRows
import com.sbro.emucorev.ui.settings.PerGameControlFeelItem
import com.sbro.emucorev.ui.settings.PerGameTouchThroughItem
import com.sbro.emucorev.ui.settings.PerGameInputRemapItem
import com.sbro.emucorev.ui.settings.msaaOptions
import com.sbro.emucorev.ui.theme.CardContentPadding
import com.sbro.emucorev.ui.theme.ScreenContentBottomPadding
import com.sbro.emucorev.ui.theme.ScreenHorizontalPadding
import com.sbro.emucorev.ui.shaders.RetroArchShaderFeaturePanel
import com.sbro.emucorev.ui.shaders.RetroArchShaderUiContext
import com.sbro.emucorev.core.GpuMemoryMapping
import com.sbro.emucorev.core.LiveGraphicsSettings
import kotlin.math.roundToInt
import com.sbro.emucorev.ui.common.FadingLazyRow
import com.sbro.emucorev.ui.common.fadingHorizontalScroll
import com.sbro.emucorev.ui.common.FadingLazyColumn

@OptIn(ExperimentalLayoutApi::class, ExperimentalFoundationApi::class)
@Composable
fun GameManagerScreen(
    initialTitleId: String? = null,
    onMenuClick: (() -> Unit)? = null,
    onBackClick: (() -> Unit)? = null,
    onOpenGpuDriverManager: (String?) -> Unit = {},
    onOpenTouchLayoutEditor: (String?) -> Unit = {},
    viewModel: GameManagerViewModel = viewModel()
) {
    val uiState by viewModel.uiState.collectAsState()
    val context = LocalContext.current
    val publishedDevice by DeviceGpuInfoProvider.snapshot.collectAsState()
    val device = publishedDevice ?: DeviceGpuInfoProvider.get(context)
    androidx.compose.runtime.LaunchedEffect(context) { DeviceGpuInfoProvider.ensureLoaded(context) }
    val touchLayoutRepository = remember(context) { TouchControlLayoutRepository(context) }
    var hasTouchLayoutOverride by remember { mutableStateOf(false) }
    val lifecycleOwner = LocalLifecycleOwner.current
    val resumeTitleId by rememberUpdatedState(initialTitleId ?: uiState.selectedTitleId)
    val topInset = WindowInsets.statusBarsIgnoringVisibility.asPaddingValues().calculateTopPadding()
    val stickyInset = stickyTabTopInset()
    val screenListState = rememberLazyListState()
    val tabsPinned = rememberStickyTabHeaderPinned(screenListState, "pinned-tabs")
    val tvUi = LocalTvUiEnvironment.current.enabled
    val touch = touchSettingsShown()
    val tabs = remember(touch) { GameManagerTab.entries.filter { touch || it != GameManagerTab.Controls } }
    val tabbed = rememberTabbedScreen(tabs, GameManagerTab.Graphics)
    remember(tabbed, tabs) { tabbed.tabs.update(tabs) }

    androidx.compose.runtime.LaunchedEffect(initialTitleId) {
        initialTitleId?.takeIf(String::isNotBlank)?.let(viewModel::selectGame)
    }

    androidx.compose.runtime.LaunchedEffect(uiState.selectedTitleId) {
        hasTouchLayoutOverride = uiState.selectedTitleId?.let(touchLayoutRepository::hasGameOverride) == true
    }

    DisposableEffect(lifecycleOwner, initialTitleId) {
        val observer = LifecycleEventObserver { _, event ->
            if (event == Lifecycle.Event.ON_RESUME) {
                viewModel.refresh(resumeTitleId)
                hasTouchLayoutOverride = resumeTitleId?.let(touchLayoutRepository::hasGameOverride) == true
            }
        }
        lifecycleOwner.lifecycle.addObserver(observer)
        onDispose { lifecycleOwner.lifecycle.removeObserver(observer) }
    }

    /** What [tab] holds; its cards are lists of rows. */
    val profileBlocks: @Composable (GameManagerTab) -> List<SettingsBlock> = { tab ->
        when (tab) {
            GameManagerTab.Graphics -> graphicsProfileBlocks(
                titleId = uiState.selectedTitleId,
                config = uiState.config,
                device = device,
                defaults = uiState.defaults,
                installedGpuDrivers = uiState.installedGpuDrivers,
                customDriverOverride = uiState.customDriverOverride,
                onOpenGpuDriverManager = { onOpenGpuDriverManager(uiState.selectedTitleId) },
                onUpdate = viewModel::updateSelected,
                onDriverOverrideSelected = viewModel::selectCustomDriverOverride,
                frameGenerationOverride = uiState.frameGenerationOverride,
                onFrameGenerationSelected = viewModel::selectFrameGeneration
            )
            GameManagerTab.Performance -> performanceProfileBlocks(uiState.config, uiState.defaults, viewModel::updateSelected)
            GameManagerTab.Audio -> audioProfileBlocks(uiState.config, uiState.defaults, viewModel::updateSelected)
            GameManagerTab.Overlay -> overlayProfileBlocks(uiState.selectedTitleId, uiState.config, uiState.defaults, viewModel::updateSelected)
            GameManagerTab.Gamepad -> gamepadProfileBlocks(uiState.config, uiState.defaults, viewModel::updateSelected) + settingsBlocks {
                block("gm-mapping") {
                    key(uiState.selectedTitleId) {
                        PerGameGamepadMappingSection(uiState.config, uiState.defaults.gamepadBindings) { bindings ->
                            viewModel.updateSelected { it.copy(gamepadBindings = bindings) }
                        }
                    }
                }
                block("gm-keyboard") {
                    PerGameKeyboardMouseSettingsSection(
                        override = uiState.keyboardMouse,
                        globalSettings = uiState.globalKeyboardMouse,
                        onOverrideChange = viewModel::updateSelectedKeyboardMouse
                    )
                }
            }
            GameManagerTab.Controls -> settingsBlocks {
                block("gm-touch-layout") {
                    GameManagerTouchLayoutSection(
                        hasOverride = hasTouchLayoutOverride,
                        onEdit = { onOpenTouchLayoutEditor(uiState.selectedTitleId) },
                        onUseGlobal = {
                            uiState.selectedTitleId?.let(touchLayoutRepository::clearForGame)
                            hasTouchLayoutOverride = false
                        }
                    )
                }
                uiState.selectedTitleId?.takeIf { it.isNotBlank() }?.let { titleId ->
                    block("gm-remap") {
                        // The game's own button remap and on-screen stick feel (input-remap.json).
                        SectionCard(title = stringResource(R.string.controls_remap_section)) {
                            key(titleId) {
                                PerGameInputRemapItem(titleId)
                                PerGameControlFeelItem(titleId)
                                PerGameTouchThroughItem(titleId)
                            }
                        }
                    }
                }
            }
        }
    }

    // A phone or a tablet: the bar with the chosen game scrolls away, the tabs stay and their pages are swiped.
    if (!tvUi && !uiState.isLoading && uiState.games.isNotEmpty()) {
        val scope = rememberCoroutineScope()
        val tabFocus = remember { FocusRequester() }
        val rowHeights = remember { HashMap<String, Int>() }
        LaunchedEffect(tabbed) { snapshotFlow { tabbed.tabs.settled }.collect(tabbed.tabs::rewindOthers) }
        fun step(by: Int) {
            val at = tabs.indexOf(tabbed.tabs.aimedAt).coerceAtLeast(0)
            // From inside a page the focus goes up first, to the tabs.
            val _ = runCatching { tabFocus.requestFocus() }
            tabbed.tabs.goTo(tabs[(at + by + tabs.size) % tabs.size], scope)
        }
        ProvideGamepadShoulderActions(everywhere = true, onPrevious = { step(-1) }, onNext = { step(1) })
        CollapsingHeaderLayout(
            state = tabbed.bar,
            list = { tabbed.tabs.list(tabbed.tabs.current) },
            modifier = Modifier
                .fillMaxSize()
                .background(MaterialTheme.colorScheme.background)
                .navigationBarsPadding()
                .padding(top = stickyInset),
            bar = {
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(top = (topInset - stickyInset).coerceAtLeast(0.dp), bottom = 8.dp),
                    verticalArrangement = Arrangement.spacedBy(14.dp)
                ) {
                    ScreenTopBar(
                        title = stringResource(R.string.game_manager_title),
                        onBackClick = onBackClick,
                        onMenuClick = onMenuClick,
                        modifier = Modifier.padding(horizontal = ScreenHorizontalPadding)
                    )
                    Row(
                        modifier = Modifier.fillMaxWidth().padding(horizontal = ScreenHorizontalPadding),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(8.dp)
                    ) {
                        GamePickerButton(
                            games = uiState.games,
                            selectedTitleId = uiState.selectedTitleId,
                            onSelected = { viewModel.selectGame(it.titleId) },
                            modifier = Modifier.weight(1f)
                        )
                        IconButton(onClick = viewModel::resetSelectedToGlobal, enabled = uiState.hasCustomProfile) {
                            Icon(
                                imageVector = Icons.Rounded.RestartAlt,
                                contentDescription = stringResource(R.string.game_manager_reset_global)
                            )
                        }
                    }
                }
            },
            strip = {
                StickyTabHeader(showDivider = tabbed.bar.pinned) {
                    PagedTabStrip(
                        state = tabbed.tabs,
                        onSelected = { tabbed.tabs.goTo(it, scope) },
                        label = { stringResource(it.title) },
                        icon = null,
                        selectedTabFocusRequester = tabFocus,
                        modifier = Modifier.padding(vertical = 6.dp)
                    )
                }
            },
            pages = {
                SwipedPages(tabbed.tabs) { tab, pageModifier ->
                    val blocks = profileBlocks(tab)
                    SwipedPageList(tabbed.tabs.list(tab), pageModifier) {
                        item(key = "top") { Spacer(Modifier.height(8.dp)) }
                        settingsBlocks(blocks, rowHeights, 14.dp)
                        item(key = "bottom") { Spacer(Modifier.imePadding().height(ScreenContentBottomPadding)) }
                    }
                }
            }
        )
    } else FadingLazyColumn(
        state = screenListState,
        modifier = Modifier
            .fillMaxSize()
            .background(MaterialTheme.colorScheme.background)
            .navigationBarsPadding()
            .padding(top = stickyInset),
        contentPadding = androidx.compose.foundation.layout.PaddingValues(
            top = (topInset - stickyInset).coerceAtLeast(0.dp),
            bottom = ScreenContentBottomPadding
        ),
        verticalArrangement = Arrangement.spacedBy(14.dp)
    ) {
        item {
            ScreenTopBar(
                title = stringResource(R.string.game_manager_title),
                onBackClick = onBackClick,
                onMenuClick = onMenuClick,
                modifier = Modifier.padding(horizontal = ScreenHorizontalPadding)
            )
        }

        if (uiState.isLoading) {
            item {
                Box(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(vertical = 64.dp),
                    contentAlignment = Alignment.Center
                ) {
                    PremiumLoadingAnimation(size = 64.dp)
                }
            }
        } else if (uiState.games.isEmpty()) {
            item {
                EmptyGameManagerState()
            }
        } else {
            item {
                GamePicker(
                    games = uiState.games,
                    selectedTitleId = uiState.selectedTitleId,
                    selectedGame = uiState.selectedGame,
                    hasCustomProfile = uiState.hasCustomProfile,
                    onReset = viewModel::resetSelectedToGlobal,
                    onSelect = viewModel::selectGame
                )
            }
            stickyHeader(key = "pinned-tabs") {
                StickyTabHeader(showDivider = tabsPinned) {
                    GameManagerTabs(tabs = tabs, selectedTab = tabbed.tabs.current, onSelected = tabbed.tabs::snapTo)
                }
            }
            item {
                val selectedTab = tabbed.tabs.current
                if (selectedTab == GameManagerTab.Gamepad || selectedTab == GameManagerTab.Controls) {
                    Column(verticalArrangement = Arrangement.spacedBy(18.dp)) { SettingsBlocksColumn(profileBlocks(selectedTab)) }
                } else {
                    SettingsBlocksColumn(profileBlocks(selectedTab))
                }
            }
        }
    }
}

private enum class GameManagerTab(@param:StringRes val title: Int) {
    Graphics(R.string.settings_tab_graphics),
    Performance(R.string.game_manager_system_performance),
    Audio(R.string.settings_core_audio_title),
    Overlay(R.string.settings_tab_overlay),
    Gamepad(R.string.settings_gamepad_section),
    Controls(R.string.touch_layout_settings_title)
}

@Composable
private fun GameManagerTabs(
    tabs: List<GameManagerTab>,
    selectedTab: GameManagerTab,
    onSelected: (GameManagerTab) -> Unit
) {
    val listState = rememberLazyListState()
    LaunchedEffect(selectedTab) {
        val selectedIndex = tabs.indexOf(selectedTab).coerceAtLeast(0)
        var selectedItem = listState.layoutInfo.visibleItemsInfo.firstOrNull { it.index == selectedIndex }
        if (selectedItem == null) {
            listState.scrollToItem(selectedIndex)
            withFrameNanos { }
            selectedItem = listState.layoutInfo.visibleItemsInfo.firstOrNull { it.index == selectedIndex }
        }
        selectedItem?.let { item ->
            val layout = listState.layoutInfo
            val delta = centeredTabScrollDelta(item.offset, item.size,
                layout.viewportStartOffset, layout.viewportEndOffset)
            if (kotlin.math.abs(delta) > 1f) listState.animateScrollBy(delta)
        }
    }
    FadingLazyRow(
        modifier = Modifier.tvFocusGroup(),
        state = listState,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
        contentPadding = androidx.compose.foundation.layout.PaddingValues(horizontal = ScreenHorizontalPadding)
    ) {
        items(tabs, key = { it.name }) { tab ->
            FilterChip(
                shape = neonChipShape(),
                selected = selectedTab == tab,
                onClick = { onSelected(tab) },
                colors = com.sbro.emucorev.ui.common.premiumFilterChipColors(),
                label = { Text(stringResource(tab.title)) }
            )
        }
    }
}

@Composable
private fun GameManagerTouchLayoutSection(
    hasOverride: Boolean,
    onEdit: () -> Unit,
    onUseGlobal: () -> Unit
) {
    SectionCard(
        title = stringResource(R.string.touch_layout_settings_title),
        contentPadding = androidx.compose.foundation.layout.PaddingValues(CardContentPadding)
    ) {
        Text(
            text = stringResource(
                if (hasOverride) R.string.touch_layout_game_custom else R.string.touch_layout_game_inherited
            ),
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            OutlinedButton(onClick = onEdit, shape = neonButtonShape()) {
                Text(stringResource(R.string.touch_layout_edit))
            }
            if (hasOverride) {
                OutlinedButton(onClick = onUseGlobal, shape = neonButtonShape()) {
                    Text(stringResource(R.string.touch_layout_use_global))
                }
            }
        }
    }
}

@Composable
private fun EmptyGameManagerState() {
    Box(
        modifier = Modifier
            .fillMaxWidth()
            .height(360.dp),
        contentAlignment = Alignment.Center
    ) {
        Column(
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            Icon(
                imageVector = Icons.Rounded.SportsEsports,
                contentDescription = null,
                modifier = Modifier.size(48.dp),
                tint = MaterialTheme.colorScheme.primary
            )
            Text(
                text = stringResource(R.string.game_manager_empty_title),
                style = MaterialTheme.typography.titleLarge.copy(fontWeight = FontWeight.Bold),
                color = MaterialTheme.colorScheme.onBackground,
                textAlign = TextAlign.Center
            )
            Text(
                text = stringResource(R.string.game_manager_empty_body),
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                textAlign = TextAlign.Center
            )
        }
    }
}

@Composable
private fun GamePicker(
    games: List<InstalledVitaGame>,
    selectedTitleId: String?,
    selectedGame: InstalledVitaGame?,
    hasCustomProfile: Boolean,
    onReset: () -> Unit,
    onSelect: (String) -> Unit
) {
    val listState = rememberLazyListState()
    val gameIds = games.map { it.titleId }
    LaunchedEffect(selectedTitleId, gameIds) {
        if (gameIds.isEmpty()) return@LaunchedEffect
        val selectedIndex = gameIds.indexOf(selectedTitleId).coerceAtLeast(0)
        var selectedItem = listState.layoutInfo.visibleItemsInfo.firstOrNull { it.index == selectedIndex }
        if (selectedItem == null) {
            listState.scrollToItem(selectedIndex)
            withFrameNanos { }
            selectedItem = listState.layoutInfo.visibleItemsInfo.firstOrNull { it.index == selectedIndex }
        }
        selectedItem?.let { item ->
            val layout = listState.layoutInfo
            val delta = centeredTabScrollDelta(item.offset, item.size,
                layout.viewportStartOffset, layout.viewportEndOffset)
            if (kotlin.math.abs(delta) > 1f) listState.animateScrollBy(delta)
        }
    }
    NameAndChoices(10.dp) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = ScreenHorizontalPadding),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = stringResource(R.string.game_manager_choose_game),
                    style = MaterialTheme.typography.headlineSmall.copy(fontWeight = FontWeight.Bold),
                    color = MaterialTheme.colorScheme.onBackground
                )
                Text(
                    text = selectedGame?.let { "${it.title} · ${it.titleId}" }.orEmpty(),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
            }
            IconButton(
                onClick = onReset,
                enabled = hasCustomProfile
            ) {
                Icon(
                    imageVector = Icons.Rounded.RestartAlt,
                    contentDescription = stringResource(R.string.game_manager_reset_global)
                )
            }
        }
        FadingLazyRow(
            modifier = Modifier.tvFocusGroup(),
            state = listState,
            horizontalArrangement = Arrangement.spacedBy(12.dp),
            contentPadding = androidx.compose.foundation.layout.PaddingValues(horizontal = ScreenHorizontalPadding)
        ) {
            items(games, key = { it.titleId }) { game ->
                val selected = game.titleId == selectedTitleId
                Surface(
        modifier = Modifier.tvChosen(selected).controllerFocus(shape = neonShape(18.dp), outlined = selected),
                    onClick = { onSelect(game.titleId) },
                    shape = neonShape(18.dp),
                    color = if (selected) MaterialTheme.colorScheme.primaryContainer.copy(alpha = 0.55f) else MaterialTheme.colorScheme.surface,
                    border = BorderStroke(
                        if (selected) 2.dp else 1.dp,
                        if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outlineVariant
                    )
                ) {
                    Row(
                        modifier = Modifier.padding(10.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(10.dp)
                    ) {
                        Surface(
                            modifier = Modifier.size(width = 32.dp, height = 48.dp),
                            shape = androidx.compose.ui.graphics.RectangleShape,
                            color = androidx.compose.ui.graphics.Color.Transparent,
                        ) {
                            GameCoverArt(
                                titleId = game.titleId,
                                fallbackIconPath = game.iconPath,
                                contentDescription = game.title,
                                fallbackTitle = game.title,
                                modifier = Modifier.fillMaxSize()
                            )
                        }
                        Column(modifier = Modifier.size(width = 178.dp, height = 46.dp)) {
                            Text(
                                text = game.title,
                                style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.SemiBold),
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis
                            )
                            Text(
                                text = game.titleId,
                                style = MaterialTheme.typography.labelMedium,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis
                            )
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun graphicsProfileBlocks(
    titleId: String?,
    config: VitaCoreConfig,
    device: DeviceGpuSnapshot,
    defaults: VitaCoreConfig,
    installedGpuDrivers: List<InstalledGpuDriver>,
    customDriverOverride: String?,
    onOpenGpuDriverManager: () -> Unit,
    onUpdate: ((VitaCoreConfig) -> VitaCoreConfig) -> Unit,
    onDriverOverrideSelected: (String?) -> Unit,
    frameGenerationOverride: String?,
    onFrameGenerationSelected: (String?) -> Unit
): List<SettingsBlock> {
    val title = stringResource(R.string.settings_tab_graphics)
    // Outlives its row, so that scrolling away does not stop a download of the patch list.
    val frameRateScope = rememberCoroutineScope()
    val frameRateTitle = titleId?.takeIf(GameFrameRate::isValidTitleId)
    return settingsBlocks {
        section("gm-graphics", title, padding = CardContentPadding) {
            row("driver") {
                GpuDriverChoiceRow(
                    device = device,
                    globalDriverName = defaults.customDriverName,
                    customDriverOverride = customDriverOverride,
                    installedGpuDrivers = installedGpuDrivers,
                    onOpenGpuDriverManager = onOpenGpuDriverManager,
                    onReset = { onDriverOverrideSelected(null) }
                )
            }
            row("resolution") {
                SliderRow(
                    title = stringResource(R.string.settings_core_resolution_label),
                    description = stringResource(R.string.settings_help_resolution),
                    valueText = LiveGraphicsSettings.formatResolution(config.resolutionMultiplier),
                    value = config.resolutionMultiplier,
                    valueRange = LiveGraphicsSettings.resolutionRange,
                    steps = LiveGraphicsSettings.RESOLUTION_SLIDER_STEPS,
                    onReset = { onUpdate { it.copy(resolutionMultiplier = defaults.resolutionMultiplier) } },
                    onChange = { value -> onUpdate { it.copy(resolutionMultiplier = LiveGraphicsSettings.resolutionAtIndex(LiveGraphicsSettings.resolutionIndex(value))) } }
                )
            }
            row("msaa") {
                IntChoiceRow(
                    title = stringResource(R.string.settings_core_msaa),
                    description = stringResource(R.string.settings_help_msaa),
                    selected = config.msaaSamples,
                    options = msaaOptions(),
                    onReset = { onUpdate { it.copy(msaaSamples = defaults.msaaSamples) } }
                ) { samples -> onUpdate { it.copy(msaaSamples = samples) } }
            }
            row("anisotropic") {
                SliderRow(
                    title = stringResource(R.string.settings_core_anisotropic_label),
                    description = stringResource(R.string.settings_help_anisotropic),
                    valueText = stringResource(R.string.settings_core_anisotropic_value, config.anisotropicFiltering),
                    value = listOf(1, 2, 4, 8, 16).indexOf(config.anisotropicFiltering).coerceAtLeast(0).toFloat(),
                    valueRange = 0f..4f,
                    steps = 3,
                    onReset = { onUpdate { it.copy(anisotropicFiltering = defaults.anisotropicFiltering) } },
                    onChange = { value -> onUpdate { cfg -> cfg.copy(anisotropicFiltering = listOf(1, 2, 4, 8, 16)[value.roundToInt().coerceIn(0, 4)]) } }
                )
            }
            row("screen-filter") {
                ChoiceRow(stringResource(R.string.settings_core_screen_filter_label), stringResource(R.string.settings_help_screen_filter), config.screenFilter, LiveGraphicsSettings.screenFilters, { onUpdate { it.copy(screenFilter = defaults.screenFilter) } }) {
                    onUpdate { cfg -> cfg.copy(screenFilter = it) }
                }
            }
            row("frame-generation") {
                ChoiceContainer(
                    stringResource(R.string.settings_frame_generation),
                    stringResource(R.string.settings_help_frame_generation),
                    onReset = { onFrameGenerationSelected(null) }
                ) {
                    for (mode in listOf<String?>(null) + LiveGraphicsSettings.frameGenerationModes) {
                        FilterChip(
                            shape = neonChipShape(),
                            selected = frameGenerationOverride == mode,
                            onClick = { onFrameGenerationSelected(mode) },
                            colors = com.sbro.emucorev.ui.common.premiumFilterChipColors(),
                            label = { Text(stringResource(frameGenerationLabel(mode))) }
                        )
                    }
                }
            }
            row("memory-mapping") {
                ChoiceContainer(
                    stringResource(R.string.settings_gpu_memory_mapping),
                    stringResource(R.string.settings_help_gpu_memory_mapping),
                    onReset = { onUpdate { it.copy(memoryMapping = defaults.memoryMapping) } }
                ) {
                    for ((value, label) in GpuMemoryMapping.options) {
                        FilterChip(
                            shape = neonChipShape(),
                            selected = config.memoryMapping == value,
                            onClick = { onUpdate { it.copy(memoryMapping = value) } },
                            colors = com.sbro.emucorev.ui.common.premiumFilterChipColors(),
                            label = { Text(label) }
                        )
                    }
                }
            }
            row("high-accuracy") {
                ToggleRow(stringResource(R.string.settings_core_high_accuracy), config.highAccuracy, stringResource(R.string.settings_help_high_accuracy), { onUpdate { it.copy(highAccuracy = defaults.highAccuracy) } }) { onUpdate { cfg -> cfg.copy(highAccuracy = it) } }
            }
            row("vsync") {
                ToggleRow(stringResource(R.string.settings_core_vsync), config.vSync, stringResource(R.string.settings_help_vsync), { onUpdate { it.copy(vSync = defaults.vSync) } }) { onUpdate { cfg -> cfg.copy(vSync = it) } }
            }
            row("stretch") {
                ToggleRow(stringResource(R.string.settings_core_stretch_display), config.stretchDisplayArea, stringResource(R.string.settings_help_stretch_display), { onUpdate { it.copy(stretchDisplayArea = defaults.stretchDisplayArea) } }) { onUpdate { cfg -> cfg.copy(stretchDisplayArea = it) } }
            }
            row("frame-limit") {
                SliderRow(
                    title = stringResource(R.string.settings_frame_limit),
                    description = stringResource(R.string.settings_help_frame_limit),
                    valueText = if (config.frameLimit == FrameLimit.AUTO) {
                        stringResource(R.string.settings_frame_limit_auto)
                    } else {
                        stringResource(R.string.settings_frame_limit_value, FrameLimit.normalize(config.frameLimit))
                    },
                    value = FrameLimit.toSlider(config.frameLimit),
                    valueRange = FrameLimit.sliderRange,
                    steps = FrameLimit.SLIDER_STEPS,
                    onReset = { onUpdate { it.copy(frameLimit = defaults.frameLimit) } },
                    onChange = { value -> onUpdate { cfg -> cfg.copy(frameLimit = FrameLimit.fromSlider(value)) } }
                )
            }
            if (frameRateTitle != null) {
                row("frame-rate") {
                    key(frameRateTitle) { PerGameFrameRateItem(frameRateTitle, frameRateScope) }
                }
            }
            row("async-pipeline") {
                ToggleRow(stringResource(R.string.settings_core_async_pipeline), config.asyncPipelineCompilation, stringResource(R.string.settings_help_async_pipeline), { onUpdate { it.copy(asyncPipelineCompilation = defaults.asyncPipelineCompilation) } }) { onUpdate { cfg -> cfg.copy(asyncPipelineCompilation = it) } }
            }
            row("shader-cache") {
                ToggleRow(stringResource(R.string.settings_shader_cache), config.shaderCache, stringResource(R.string.settings_help_shader_cache), { onUpdate { it.copy(shaderCache = defaults.shaderCache) } }) { onUpdate { cfg -> cfg.copy(shaderCache = it) } }
            }
            row("shader-notice") {
                ToggleRow(stringResource(R.string.settings_core_shader_compilation_notice), config.showCompileShaders, stringResource(R.string.settings_help_shader_compilation_notice), { onUpdate { it.copy(showCompileShaders = defaults.showCompileShaders) } }) { onUpdate { cfg -> cfg.copy(showCompileShaders = it) } }
            }
        }
        block("gm-shaders") {
            RetroArchShaderFeaturePanel(
                context = RetroArchShaderUiContext.PER_GAME,
                titleId = titleId,
            )
        }
    }
}

@Composable
private fun GpuDriverChoiceRow(
    device: DeviceGpuSnapshot,
    globalDriverName: String,
    customDriverOverride: String?,
    installedGpuDrivers: List<InstalledGpuDriver>,
    onOpenGpuDriverManager: () -> Unit,
    onReset: () -> Unit
) {
    val selection = GpuDriverCompatibility.resolveSelection(globalDriverName, customDriverOverride, device, installedGpuDrivers)
    val (selectionTitle, selectionDetail) = gpuDriverSelectionSummary(selection, true)
    val status = if (selectionDetail.isEmpty()) selectionTitle else selectionTitle + "\n" + selectionDetail

    SettingContainer(
        title = stringResource(R.string.settings_gpu_driver),
        description = stringResource(R.string.settings_help_gpu_driver),
        onReset = onReset
    ) {
        Text(
            text = status,
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
        val selectedLabel = when {
            customDriverOverride == null -> stringResource(R.string.settings_gpu_driver_global)
            customDriverOverride.isBlank() -> stringResource(R.string.settings_gpu_driver_system)
            else -> customDriverOverride
        }
        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            FilterChip(
                shape = neonChipShape(),
                selected = true,
                onClick = onOpenGpuDriverManager,
                colors = com.sbro.emucorev.ui.common.premiumFilterChipColors(),
                label = {
                    Text(
                        text = selectedLabel,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                }
            )
        }
        if (installedGpuDrivers.isEmpty()) {
            Text(
                text = stringResource(R.string.settings_gpu_driver_none_installed),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant
            )
        }
        OutlinedButton(
            shape = neonButtonShape(),
            onClick = onOpenGpuDriverManager,
            modifier = Modifier.fillMaxWidth()
        ) {
            Text(stringResource(R.string.settings_gpu_driver_manage))
        }
    }
}

@Composable
private fun performanceProfileBlocks(
    config: VitaCoreConfig,
    defaults: VitaCoreConfig,
    onUpdate: ((VitaCoreConfig) -> VitaCoreConfig) -> Unit

): List<SettingsBlock> {
    val title = stringResource(R.string.game_manager_system_performance)
    return settingsBlocks {
        section("gm-performance", title, padding = CardContentPadding) {
            row("loading-delay") {
                SliderRow(
                    title = stringResource(R.string.settings_file_loading_delay),
                    description = stringResource(R.string.settings_help_file_loading_delay),
                    valueText = stringResource(R.string.settings_file_loading_delay_value, config.fileLoadingDelay),
                    value = config.fileLoadingDelay.toFloat(),
                    valueRange = 0f..500f,
                    steps = 0,
                    onReset = { onUpdate { it.copy(fileLoadingDelay = defaults.fileLoadingDelay) } },
                    onChange = { value -> onUpdate { it.copy(fileLoadingDelay = value.roundToInt()) } }
                )
            }
            row("pstv") {
                ToggleRow(stringResource(R.string.settings_core_pstv_mode), config.pstvMode, stringResource(R.string.settings_help_pstv_mode), { onUpdate { it.copy(pstvMode = defaults.pstvMode) } }) { onUpdate { cfg -> cfg.copy(pstvMode = it) } }
            }
            row("psn") {
                ToggleRow(stringResource(R.string.game_manager_psn_signed_in), config.psnSignedIn, stringResource(R.string.settings_help_psn_signed_in), { onUpdate { it.copy(psnSignedIn = defaults.psnSignedIn) } }) { onUpdate { cfg -> cfg.copy(psnSignedIn = it) } }
            }
        }
    }
}

@Composable
private fun audioProfileBlocks(
    config: VitaCoreConfig,
    defaults: VitaCoreConfig,
    onUpdate: ((VitaCoreConfig) -> VitaCoreConfig) -> Unit

): List<SettingsBlock> {
    // Per-game microphone override; the permission status and the level test live in the global Settings.
    val context = androidx.compose.ui.platform.LocalContext.current
    val micDevices = remember { com.sbro.emucorev.core.MicrophoneSupport.listInputDevices(context) }
    val micAuto = stringResource(R.string.settings_mic_input_auto)
    val micLabels = micDevices.map { com.sbro.emucorev.ui.settings.micDeviceLabel(it) }
    val title = stringResource(R.string.settings_core_audio_title)
    val microphone = stringResource(R.string.settings_mic_title)
    return settingsBlocks {
        section("gm-audio", title, padding = CardContentPadding) {
            row("volume") {
                SliderRow(
                    title = stringResource(R.string.settings_core_audio_volume_label),
                    description = stringResource(R.string.settings_help_audio_volume),
                    valueText = stringResource(R.string.settings_core_audio_volume_value, config.audioVolume),
                    value = config.audioVolume.toFloat(),
                    valueRange = 0f..100f,
                    onReset = { onUpdate { it.copy(audioVolume = defaults.audioVolume) } },
                    onChange = { value -> onUpdate { it.copy(audioVolume = value.toInt()) } }
                )
            }
            row("ngs") {
                ToggleRow(stringResource(R.string.settings_core_ngs_enable), config.ngsEnable, stringResource(R.string.settings_help_ngs_enable), { onUpdate { it.copy(ngsEnable = defaults.ngsEnable) } }) { onUpdate { cfg -> cfg.copy(ngsEnable = it) } }
            }
        }
        section("gm-microphone", microphone, padding = CardContentPadding) {
            row("enable") {
                ToggleRow(stringResource(R.string.settings_mic_enable), config.micEnabled, stringResource(R.string.settings_help_mic_enable), { onUpdate { it.copy(micEnabled = defaults.micEnabled) } }) { onUpdate { cfg -> cfg.copy(micEnabled = it) } }
            }
            if (micDevices.isNotEmpty()) {
                row("device") {
                    val selected = micDevices.indexOfFirst { it.key == config.micInputDevice }.let { if (it >= 0) micLabels[it] else micAuto }
                    ChoiceRow(stringResource(R.string.settings_mic_input_device), stringResource(R.string.settings_help_mic_input_device), selected, listOf(micAuto) + micLabels, { onUpdate { it.copy(micInputDevice = defaults.micInputDevice) } }) { label ->
                        val index = micLabels.indexOf(label)
                        onUpdate { cfg -> cfg.copy(micInputDevice = if (index >= 0) micDevices[index].key else "") }
                    }
                }
            }
            row("gain") {
                SliderRow(
                    title = stringResource(R.string.settings_mic_gain),
                    description = stringResource(R.string.settings_help_mic_gain),
                    valueText = stringResource(R.string.settings_mic_gain_value, config.micGainPercent),
                    value = config.micGainPercent.toFloat(),
                    valueRange = com.sbro.emucorev.core.MIC_GAIN_MIN.toFloat()..com.sbro.emucorev.core.MIC_GAIN_MAX.toFloat(),
                    onReset = { onUpdate { it.copy(micGainPercent = defaults.micGainPercent) } },
                    onChange = { value -> onUpdate { it.copy(micGainPercent = value.toInt()) } }
                )
            }
        }
    }
}

@Composable
private fun overlayProfileBlocks(
    titleId: String?,
    config: VitaCoreConfig,
    defaults: VitaCoreConfig,
    onUpdate: ((VitaCoreConfig) -> VitaCoreConfig) -> Unit

): List<SettingsBlock> {
    val title = stringResource(R.string.settings_tab_overlay)
    return settingsBlocks {
        block("gm-stats") {
            com.sbro.emucorev.ui.settings.PerformanceStatsSettingsSection(extraRowPadding = 0.dp, gameManagerStyle = true, titleId = titleId)
        }
        section("gm-overlay", title, padding = CardContentPadding) {
            row("gamepad-overlay") {
                ToggleRow(stringResource(R.string.settings_core_gamepad_overlay), config.enableGamepadOverlay, stringResource(R.string.settings_help_gamepad_overlay), { onUpdate { it.copy(enableGamepadOverlay = defaults.enableGamepadOverlay) } }) { onUpdate { cfg -> cfg.copy(enableGamepadOverlay = it) } }
            }
            row("scale") {
                SliderRow(
                    title = stringResource(R.string.settings_core_overlay_scale_label),
                    description = stringResource(R.string.settings_help_overlay_scale),
                    valueText = stringResource(R.string.settings_core_overlay_scale_value, config.overlayScale),
                    value = config.overlayScale,
                    valueRange = 0.5f..2f,
                    steps = 14,
                    onReset = { onUpdate { it.copy(overlayScale = defaults.overlayScale) } },
                    onChange = { value -> onUpdate { it.copy(overlayScale = (value * 10).roundToInt() / 10f) } }
                )
            }
            row("opacity") {
                SliderRow(
                    title = stringResource(R.string.settings_core_overlay_opacity_label),
                    description = stringResource(R.string.settings_help_overlay_opacity),
                    valueText = stringResource(R.string.settings_core_overlay_opacity_value, config.overlayOpacity),
                    value = config.overlayOpacity.toFloat(),
                    valueRange = 10f..100f,
                    steps = 8,
                    onReset = { onUpdate { it.copy(overlayOpacity = defaults.overlayOpacity) } },
                    onChange = { value -> onUpdate { it.copy(overlayOpacity = value.roundToInt()) } }
                )
            }
        }
    }
}

@Composable
private fun gamepadProfileBlocks(
    config: VitaCoreConfig,
    defaults: VitaCoreConfig,
    onUpdate: ((VitaCoreConfig) -> VitaCoreConfig) -> Unit

): List<SettingsBlock> {
    val touchTitle = stringResource(R.string.settings_touch_controls_section)
    val gyroTitle = stringResource(R.string.settings_gyro_mode)
    val gamepadTitle = stringResource(R.string.settings_gamepad_section)
    return settingsBlocks {
        section("gm-touch", touchTitle, padding = CardContentPadding) {
            row("haptics") {
                ToggleRow(
                    stringResource(R.string.settings_touch_haptics),
                    config.touchHaptics,
                    stringResource(R.string.settings_help_touch_haptics),
                    { onUpdate { it.copy(touchHaptics = defaults.touchHaptics) } }
                ) { enabled -> onUpdate { it.copy(touchHaptics = enabled) } }
            }
            row("preset") {
                IntChoiceRow(
                    title = stringResource(R.string.settings_touch_haptics_preset),
                    description = stringResource(R.string.settings_help_touch_haptics_preset),
                    selected = config.touchHapticsPreset,
                    options = listOf(
                        VitaCoreConfig.TOUCH_HAPTICS_PRESET_SOFT to stringResource(R.string.settings_touch_haptics_preset_soft),
                        VitaCoreConfig.TOUCH_HAPTICS_PRESET_BALANCED to stringResource(R.string.settings_touch_haptics_preset_balanced),
                        VitaCoreConfig.TOUCH_HAPTICS_PRESET_CRISP to stringResource(R.string.settings_touch_haptics_preset_crisp),
                        VitaCoreConfig.TOUCH_HAPTICS_PRESET_STRONG to stringResource(R.string.settings_touch_haptics_preset_strong)
                    ),
                    enabled = config.touchHaptics,
                    onReset = { onUpdate { it.copy(touchHapticsPreset = defaults.touchHapticsPreset) } }
                ) { value -> onUpdate { it.copy(touchHapticsPreset = value) } }
            }
            row("strength") {
                SliderRow(
                    title = stringResource(R.string.settings_touch_haptics_strength),
                    description = stringResource(R.string.settings_help_touch_haptics_strength),
                    valueText = stringResource(R.string.settings_gamepad_percent_value, config.touchHapticsStrength),
                    value = config.touchHapticsStrength.toFloat(),
                    valueRange = 10f..100f,
                    steps = 17,
                    enabled = config.touchHaptics,
                    onReset = { onUpdate { it.copy(touchHapticsStrength = defaults.touchHapticsStrength) } },
                    onChange = { value -> onUpdate { it.copy(touchHapticsStrength = value.roundToInt()) } }
                )
            }
        }
        section("gm-gyro", gyroTitle, padding = CardContentPadding) {
            row("mode") {
                IntChoiceRow(
                    title = stringResource(R.string.settings_gyro_mode),
                    description = stringResource(R.string.settings_help_gyro_mode),
                    selected = config.gyroMode,
                    options = listOf(
                        VitaCoreConfig.GYRO_MODE_OFF to stringResource(R.string.settings_gyro_off),
                        VitaCoreConfig.GYRO_MODE_AIM to stringResource(R.string.settings_gyro_aim),
                        VitaCoreConfig.GYRO_MODE_STEERING to stringResource(R.string.settings_gyro_steering)
                    ),
                    onReset = { onUpdate { it.copy(gyroMode = defaults.gyroMode) } }
                ) { value -> onUpdate { it.copy(gyroMode = value) } }
            }
            if (config.gyroMode != VitaCoreConfig.GYRO_MODE_OFF) {
                row("sensitivity") {
                    SliderRow(
                        title = stringResource(R.string.settings_gyro_sensitivity),
                        description = stringResource(R.string.settings_help_gyro_sensitivity),
                        valueText = stringResource(R.string.settings_gamepad_percent_value, config.gyroSensitivity),
                        value = config.gyroSensitivity.toFloat(),
                        valueRange = 25f..300f,
                        steps = 10,
                        onReset = { onUpdate { it.copy(gyroSensitivity = defaults.gyroSensitivity) } },
                        onChange = { value -> onUpdate { it.copy(gyroSensitivity = value.roundToInt()) } }
                    )
                }
                row("smoothing") {
                    SliderRow(
                        title = stringResource(R.string.settings_gyro_smoothing),
                        description = stringResource(R.string.settings_help_gyro_smoothing),
                        valueText = stringResource(R.string.settings_gamepad_percent_value, config.gyroSmoothing),
                        value = config.gyroSmoothing.toFloat(),
                        valueRange = 0f..90f,
                        steps = 8,
                        onReset = { onUpdate { it.copy(gyroSmoothing = defaults.gyroSmoothing) } },
                        onChange = { value -> onUpdate { it.copy(gyroSmoothing = value.roundToInt()) } }
                    )
                }
                row("invert-x") {
                    ToggleRow(stringResource(R.string.settings_gyro_invert_x), config.gyroInvertX, stringResource(R.string.settings_gyro_invert_x_desc), { onUpdate { it.copy(gyroInvertX = defaults.gyroInvertX) } }) { enabled -> onUpdate { it.copy(gyroInvertX = enabled) } }
                }
                if (config.gyroMode == VitaCoreConfig.GYRO_MODE_AIM) {
                    row("invert-y") {
                        ToggleRow(stringResource(R.string.settings_gyro_invert_y), config.gyroInvertY, stringResource(R.string.settings_gyro_invert_y_desc), { onUpdate { it.copy(gyroInvertY = defaults.gyroInvertY) } }) { enabled -> onUpdate { it.copy(gyroInvertY = enabled) } }
                    }
                }
            }
        }
        section("gm-gamepad", gamepadTitle, padding = CardContentPadding) {
            row("deadzone") {
                SliderRow(
                    title = stringResource(R.string.settings_gamepad_deadzone),
                    description = stringResource(R.string.settings_help_gamepad_deadzone),
                    valueText = stringResource(R.string.settings_gamepad_percent_value, (config.gamepadDeadzone * 100).roundToInt()),
                    value = config.gamepadDeadzone,
                    valueRange = 0f..0.45f,
                    steps = 8,
                    onReset = { onUpdate { it.copy(gamepadDeadzone = defaults.gamepadDeadzone) } },
                    onChange = { value -> onUpdate { it.copy(gamepadDeadzone = (value * 100).roundToInt() / 100f) } }
                )
            }
            row("analog") {
                SliderRow(
                    title = stringResource(R.string.settings_core_analog_multiplier_label),
                    description = stringResource(R.string.settings_help_analog_multiplier),
                    valueText = stringResource(R.string.settings_core_analog_multiplier_value, config.analogMultiplier),
                    value = config.analogMultiplier,
                    valueRange = 0.5f..2f,
                    steps = 14,
                    onReset = { onUpdate { it.copy(analogMultiplier = defaults.analogMultiplier) } },
                    onChange = { value -> onUpdate { it.copy(analogMultiplier = (value * 10).roundToInt() / 10f) } }
                )
            }
            row("trigger") {
                SliderRow(
                    title = stringResource(R.string.settings_gamepad_trigger_threshold),
                    description = stringResource(R.string.settings_help_gamepad_trigger_threshold),
                    valueText = stringResource(R.string.settings_gamepad_percent_value, (config.gamepadTriggerThreshold * 100).roundToInt()),
                    value = config.gamepadTriggerThreshold,
                    valueRange = 0f..0.9f,
                    steps = 8,
                    onReset = { onUpdate { it.copy(gamepadTriggerThreshold = defaults.gamepadTriggerThreshold) } },
                    onChange = { value -> onUpdate { it.copy(gamepadTriggerThreshold = (value * 100).roundToInt() / 100f) } }
                )
            }
            row("profile") {
                ChoiceRow(
                    title = stringResource(R.string.settings_gamepad_button_profile),
                    description = stringResource(R.string.settings_help_gamepad_button_profile),
                    selected = config.gamepadButtonProfile,
                    options = listOf(
                        VitaCoreConfig.GAMEPAD_PROFILE_STANDARD,
                        VitaCoreConfig.GAMEPAD_PROFILE_SWAP_CROSS_CIRCLE,
                        VitaCoreConfig.GAMEPAD_PROFILE_NINTENDO_FACE
                    ),
                    onReset = { onUpdate { it.copy(gamepadButtonProfile = defaults.gamepadButtonProfile) } }
                ) {
                    onUpdate { cfg -> cfg.copy(gamepadButtonProfile = it) }
                }
            }
            row("vibration") {
                ToggleRow(stringResource(R.string.settings_vibration_enable), config.gamepadVibration, stringResource(R.string.settings_help_vibration_enable), { onUpdate { it.copy(gamepadVibration = defaults.gamepadVibration) } }) { onUpdate { cfg -> cfg.copy(gamepadVibration = it) } }
            }
            row("strength") {
                SliderRow(
                    title = stringResource(R.string.settings_vibration_strength),
                    description = stringResource(R.string.settings_help_vibration_strength),
                    valueText = stringResource(R.string.settings_gamepad_percent_value, config.gamepadVibrationStrength),
                    value = config.gamepadVibrationStrength.toFloat(),
                    valueRange = 0f..100f,
                    steps = 19,
                    onReset = { onUpdate { it.copy(gamepadVibrationStrength = defaults.gamepadVibrationStrength) } },
                    onChange = { value -> onUpdate { it.copy(gamepadVibrationStrength = value.toInt().coerceIn(0, 100)) } }
                )
            }
            row("fallback") {
                ToggleRow(stringResource(R.string.settings_device_vibration_fallback), config.deviceVibrationFallback, stringResource(R.string.settings_help_device_vibration_fallback), { onUpdate { it.copy(deviceVibrationFallback = defaults.deviceVibrationFallback) } }) { onUpdate { cfg -> cfg.copy(deviceVibrationFallback = it) } }
            }
            row("swap-sticks") {
                ToggleRow(stringResource(R.string.settings_gamepad_swap_sticks), config.gamepadSwapSticks, stringResource(R.string.settings_help_gamepad_swap_sticks), { onUpdate { it.copy(gamepadSwapSticks = defaults.gamepadSwapSticks) } }) { onUpdate { cfg -> cfg.copy(gamepadSwapSticks = it) } }
            }
            row("invert-left-x") {
                ToggleRow(stringResource(R.string.game_manager_invert_left_x), config.gamepadInvertLeftX, stringResource(R.string.settings_help_gamepad_invert_x), { onUpdate { it.copy(gamepadInvertLeftX = defaults.gamepadInvertLeftX) } }) { onUpdate { cfg -> cfg.copy(gamepadInvertLeftX = it) } }
            }
            row("invert-left-y") {
                ToggleRow(stringResource(R.string.settings_gamepad_invert_left_y), config.gamepadInvertLeftY, stringResource(R.string.settings_help_gamepad_invert_y), { onUpdate { it.copy(gamepadInvertLeftY = defaults.gamepadInvertLeftY) } }) { onUpdate { cfg -> cfg.copy(gamepadInvertLeftY = it) } }
            }
            row("invert-right-x") {
                ToggleRow(stringResource(R.string.game_manager_invert_right_x), config.gamepadInvertRightX, stringResource(R.string.settings_help_gamepad_invert_x), { onUpdate { it.copy(gamepadInvertRightX = defaults.gamepadInvertRightX) } }) { onUpdate { cfg -> cfg.copy(gamepadInvertRightX = it) } }
            }
            row("invert-right-y") {
                ToggleRow(stringResource(R.string.settings_gamepad_invert_right_y), config.gamepadInvertRightY, stringResource(R.string.settings_help_gamepad_invert_y), { onUpdate { it.copy(gamepadInvertRightY = defaults.gamepadInvertRightY) } }) { onUpdate { cfg -> cfg.copy(gamepadInvertRightY = it) } }
            }
            row("sticks") {
                GamepadStickTuningRows(config = config, defaults = defaults, enabled = true, onChange = onUpdate)
            }
        }
    }
}

@Composable
private fun ChoiceRow(
    title: String,
    description: String = title,
    selected: String,
    options: List<String>,
    onReset: (() -> Unit)? = null,
    onSelected: (String) -> Unit
) {
    ChoiceContainer(title = title, description = description, onReset = onReset) {
        options.forEach { option ->
            FilterChip(
                shape = neonChipShape(),
                selected = selected == option,
                onClick = { onSelected(option) },
                colors = com.sbro.emucorev.ui.common.premiumFilterChipColors(),
                label = { Text(option) }
            )
        }
    }
}

@Composable
internal fun ChoiceContainer(
    title: String,
    description: String,
    onReset: (() -> Unit)? = null,
    content: @Composable androidx.compose.foundation.layout.RowScope.() -> Unit
) {
    SettingContainer(title = title, description = description, onReset = onReset) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .horizontalBleed(CardContentPadding)
                .tvFocusGroup().fadingHorizontalScroll(rememberScrollState())
                .padding(horizontal = CardContentPadding),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            content = content
        )
    }
}

@Composable
private fun IntChoiceRow(
    title: String,
    description: String = title,
    selected: Int,
    options: List<Pair<Int, String>>,
    enabled: Boolean = true,
    onReset: (() -> Unit)? = null,
    onSelected: (Int) -> Unit
) {
    SettingContainer(
        title = title,
        description = description,
        onReset = onReset,
        enabled = enabled
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .horizontalBleed(CardContentPadding)
                .tvFocusGroup().fadingHorizontalScroll(rememberScrollState())
                .padding(horizontal = CardContentPadding),
            horizontalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            options.forEach { (value, label) ->
                FilterChip(
                    shape = neonChipShape(),
                    selected = selected == value,
                    enabled = enabled,
                    onClick = { onSelected(value) },
                    colors = com.sbro.emucorev.ui.common.premiumFilterChipColors(),
                    label = { Text(label) }
                )
            }
        }
    }
}

@Composable
internal fun ToggleRow(
    title: String,
    checked: Boolean,
    description: String = title,
    onReset: (() -> Unit)? = null,
    enabled: Boolean = true,
    onCheckedChange: (Boolean) -> Unit
) {
    val aside = remember { HelpAside() }
    val shape = neonShape(18.dp)
    val interactionSource = remember { MutableInteractionSource() }
    Surface(
        modifier = Modifier
            .fillMaxWidth()
            .helpAside(aside, true)
            .gamepadFocusableCard(enabled = enabled, shape = shape, interactionSource = interactionSource, addFocusTarget = false, showIdleBorder = false)
            .combinedClickable(
                interactionSource = interactionSource,
                indication = null,
                enabled = enabled,
                onClick = { onCheckedChange(!checked) },
                onLongClick = onReset
            ),
        shape = shape,
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.22f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f))
    ) {
        Row(
            modifier = Modifier.fillMaxWidth().padding(horizontal = 10.dp, vertical = 8.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            TitleWithHelp(
                text = title,
                helpText = description,
                focusRequester = aside.button,
                returnFocusRequester = aside.row,
                modifier = Modifier.weight(1f),
                style = MaterialTheme.typography.bodyMedium.copy(fontWeight = FontWeight.SemiBold),
                color = MaterialTheme.colorScheme.onSurface.copy(alpha = if (enabled) 1f else 0.5f)
            )
            Switch(checked = checked, onCheckedChange = null, enabled = enabled)
        }
    }
}

@Composable
internal fun SliderRow(
    title: String,
    description: String = title,
    valueText: String,
    value: Float,
    valueRange: ClosedFloatingPointRange<Float>,
    steps: Int = 0,
    enabled: Boolean = true,
    onReset: () -> Unit,
    onChange: (Float) -> Unit
) {
    val slider = remember { SliderFocus() }
    SettingContainer(title = title, description = description, onReset = onReset, enabled = enabled, slider = slider) {
        Text(
            text = valueText,
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant
        )
        SyncedSlider(
            enabled = enabled,
            value = value,
            onValueChange = onChange,
            valueRange = valueRange,
            steps = steps
        )
    }
}

@Composable
private fun SettingContainer(
    title: String,
    description: String,
    onReset: (() -> Unit)? = null,
    enabled: Boolean = true,
    slider: SliderFocus? = null,
    content: @Composable ColumnScope.() -> Unit
) {
    val cardShape = neonShape(18.dp)
    val tv = LocalTvUiEnvironment.current.enabled
    Surface(
        modifier = Modifier
            .fillMaxWidth()
            .clip(cardShape)
            .then(
                if (tv) {
                    // Only what is in the card is a stop for a remote; its help resets it.
                    if (slider != null) Modifier.sliderGroup(slider) else Modifier
                } else {
                    Modifier.combinedClickable(
                        enabled = enabled,
                        onClick = {},
                        onLongClick = { onReset?.invoke() }
                    )
                }
            ),
        shape = cardShape,
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.22f),
        tonalElevation = 0.dp,
        shadowElevation = 0.dp,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f))
    ) {
        Column(
            modifier = Modifier.padding(CardContentPadding),
            verticalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(10.dp)
            ) {
                TitleWithHelp(
                    text = title,
                    helpText = description,
                    modifier = Modifier.weight(1f).then(if (slider != null) Modifier.sliderHelp(slider, enabled) else Modifier),
                    style = MaterialTheme.typography.bodyLarge.copy(fontWeight = FontWeight.SemiBold),
                    color = if (enabled) MaterialTheme.colorScheme.onSurface else MaterialTheme.colorScheme.onSurface.copy(alpha = 0.5f),
                    onResetToDefault = onReset.takeIf { tv && enabled }
                )
            }
            content()
        }
    }
}

/** The game's own frame rate or a fixed 30/60, read by the core at the next boot (the in-game menu switches it live). */
@Composable
private fun PerGameFrameRateItem(titleId: String, scope: CoroutineScope) {
    val context = LocalContext.current
    var state by remember(titleId) { mutableStateOf(GameFrameRateMenuState()) }
    LaunchedEffect(titleId) {
        state = withContext(Dispatchers.IO) {
            GameFrameRateMenuState(
                available = true,
                mode = GameFrameRate.mode(context, titleId),
                patched = titleId in GameFrameRate.patchedTitles(context),
                outcome = GameFrameRate.lastOutcome(context, titleId)
            )
        }
    }
    SettingContainer(
        title = stringResource(R.string.game_frame_rate),
        description = stringResource(R.string.game_frame_rate_help),
        onReset = { if (state.available && !state.busy && state.mode != GameFrameRateMode.DEFAULT) {
            state = state.copy(mode = GameFrameRateMode.DEFAULT, outcome = null)
            scope.launch(Dispatchers.IO) { GameFrameRate.setMode(context, titleId, GameFrameRateMode.DEFAULT) }
        } }
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .horizontalBleed(CardContentPadding)
                .tvFocusGroup().fadingHorizontalScroll(rememberScrollState())
                .padding(horizontal = CardContentPadding),
            horizontalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            GameFrameRateChips(selected = state.mode, patched = state.patched, enabled = state.available && !state.busy) { mode ->
                state = state.copy(mode = mode, outcome = null, busy = true, downloadFailed = false)
                scope.launch {
                    try {
                        withContext(Dispatchers.IO) { GameFrameRate.setMode(context, titleId, mode) }
                        if (GameFrameRateUi.needsPatchlist(mode, withContext(Dispatchers.IO) { GameFrameRate.hasPatchlist(context) })) {
                            state = state.copy(downloading = true)
                            val failed = GameFrameRate.downloadPatchlist(context).isFailure
                            val patched = withContext(Dispatchers.IO) { titleId in GameFrameRate.patchedTitles(context) }
                            state = state.copy(downloadFailed = failed, patched = patched)
                        }
                    } finally {
                        state = state.copy(busy = false, downloading = false)
                    }
                }
            }
        }
        val outcome = GameFrameRateUi.visibleOutcome(state.mode, state.outcome)
        val note = when {
            state.busy && state.downloading -> stringResource(R.string.game_frame_rate_downloading)
            outcome != null -> stringResource(GameFrameRateUi.outcomeText(outcome))
            state.mode != GameFrameRateMode.DEFAULT -> stringResource(R.string.game_frame_rate_next_boot)
            else -> null
        }
        if (state.downloadFailed) {
            Text(
                text = stringResource(R.string.game_frame_rate_download_failed),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.error
            )
        }
        note?.let {
            Text(text = it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}

