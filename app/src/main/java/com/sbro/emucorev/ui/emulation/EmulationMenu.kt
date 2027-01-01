// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

@file:OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)

package com.sbro.emucorev.ui.emulation

import com.sbro.emucorev.ui.common.frameGenerationLabel
import com.sbro.emucorev.ui.common.touchThroughLabel
import com.sbro.emucorev.ui.common.WholeWords
import androidx.compose.material.icons.automirrored.rounded.MenuBook
import com.sbro.emucorev.ui.common.focusFrame
import androidx.compose.material3.LocalMinimumInteractiveComponentSize
import androidx.compose.foundation.gestures.LocalBringIntoViewSpec
import com.sbro.emucorev.ui.settings.touchSettingsShown
import com.sbro.emucorev.ui.common.tvPane
import com.sbro.emucorev.ui.common.ProvideGamepadShoulderActions
import com.sbro.emucorev.ui.common.HelpAside
import com.sbro.emucorev.ui.common.helpAside
import com.sbro.emucorev.ui.common.NameAndChoices
import com.sbro.emucorev.ui.common.SliderFocus
import com.sbro.emucorev.ui.common.sliderGroup
import com.sbro.emucorev.ui.common.sliderHelp
import com.sbro.emucorev.ui.common.TitleWithHelp
import com.sbro.emucorev.tv.TvBringIntoView
import com.sbro.emucorev.core.LocalTvUiEnvironment
import com.sbro.emucorev.ui.common.tvChosen
import com.sbro.emucorev.ui.common.tvFocusGroup
import com.sbro.emucorev.core.GameFrameRateMode
import com.sbro.emucorev.ui.common.GameFrameRateChips
import com.sbro.emucorev.ui.common.GameFrameRateMenuState
import com.sbro.emucorev.ui.common.GameFrameRateUi
import com.sbro.emucorev.ui.common.controllerFocus
import com.sbro.emucorev.ui.common.GameCoverArt
import com.sbro.emucorev.ui.theme.neon.neonChipShape
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.focusable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.gestures.animateScrollBy
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.relocation.BringIntoViewRequester
import androidx.compose.foundation.relocation.bringIntoViewRequester
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.neon.neonShapeCorners
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.ExitToApp
import androidx.compose.material.icons.automirrored.rounded.KeyboardArrowLeft
import androidx.compose.material.icons.automirrored.rounded.KeyboardArrowRight
import androidx.compose.material.icons.rounded.Fullscreen
import androidx.compose.material.icons.rounded.TouchApp
import androidx.compose.material.icons.rounded.Gradient
import androidx.compose.material.icons.rounded.Menu
import androidx.compose.material.icons.rounded.SettingsSuggest
import androidx.compose.material.icons.rounded.AutoFixHigh
import androidx.compose.material.icons.rounded.CameraAlt
import androidx.compose.material.icons.rounded.CheckCircle
import androidx.compose.material.icons.rounded.DeleteOutline
import androidx.compose.material.icons.rounded.Edit
import androidx.compose.material.icons.rounded.EmojiEvents
import androidx.compose.material.icons.rounded.FileOpen
import androidx.compose.material.icons.rounded.Gamepad
import androidx.compose.material.icons.rounded.Keyboard
import androidx.compose.material.icons.rounded.Lock
import androidx.compose.material.icons.rounded.Pause
import androidx.compose.material.icons.rounded.PlayArrow
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material.icons.rounded.Restore
import androidx.compose.material.icons.rounded.Save
import androidx.compose.material.icons.rounded.SportsEsports
import androidx.compose.material.icons.rounded.Visibility
import androidx.compose.material.icons.rounded.VisibilityOff
import androidx.compose.material3.HorizontalDivider
import com.sbro.emucorev.ui.theme.style.CircularProgressIndicator
import com.sbro.emucorev.ui.theme.style.IconButton
import androidx.compose.material3.IconButtonDefaults
import com.sbro.emucorev.ui.theme.style.FilterChip
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import com.sbro.emucorev.ui.common.SyncedSlider
import com.sbro.emucorev.ui.theme.style.LinearProgressIndicator
import com.sbro.emucorev.ui.theme.style.Surface
import com.sbro.emucorev.ui.theme.style.Switch
import com.sbro.emucorev.ui.theme.style.themePattern
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.compositionLocalOf
import androidx.compose.runtime.withFrameNanos
import com.sbro.emucorev.ui.settings.centeredTabScrollDelta
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.scale
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.sbro.emucorev.R
import com.sbro.emucorev.core.FrameLimit
import com.sbro.emucorev.core.LiveGraphicsSettings
import com.sbro.emucorev.core.CHEATS_ENABLED
import com.sbro.emucorev.core.SaveStateRepository
import com.sbro.emucorev.core.SaveStateSlot
import com.sbro.emucorev.core.VitaCheatSnapshot
import com.sbro.emucorev.core.VitaCoreConfig
import com.sbro.emucorev.data.ControlPreferences
import com.sbro.emucorev.data.TrophyRepository
import com.sbro.emucorev.data.SaveStateAutomationPreferences
import com.sbro.emucorev.data.GameMenuLayoutStyle
import com.sbro.emucorev.data.VitaTrophy
import com.sbro.emucorev.data.VitaTrophyGrade
import com.sbro.emucorev.data.VitaTrophySet
import com.sbro.emucorev.ui.common.LocalImage
import com.sbro.emucorev.ui.common.formatPlayDuration
import com.sbro.emucorev.ui.common.horizontalBleed
import com.sbro.emucorev.ui.cheats.cheatPackFingerprint
import com.sbro.emucorev.ui.cheats.indexCheatEntries
import com.sbro.emucorev.ui.cheats.category
import com.sbro.emucorev.ui.shaders.RetroArchShaderFeaturePanel
import com.sbro.emucorev.ui.shaders.RetroArchShaderUiContext
import com.sbro.emucorev.ui.theme.neon.LocalNeonTheme
import com.sbro.emucorev.ui.theme.LocalCustomizationSettings
import com.sbro.emucorev.ui.theme.neon.NeonCrtOverlay
import com.sbro.emucorev.ui.theme.neon.neonAccentColor
import com.sbro.emucorev.ui.theme.neon.neonPillShape
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import kotlin.math.roundToInt
import com.sbro.emucorev.ui.common.FadingLazyRow
import com.sbro.emucorev.ui.common.fadingHorizontalScroll

private val BrokenBadgeColor = Color(0xFFE0575B)
private val LocalMenuScrollInset = compositionLocalOf { 7.dp }

/** The tabs of the game menu with their names, on a TV. */
private val TV_RAIL_WIDTH = 196.dp

/** Selective frame ownership from X's GameMenuLayoutHost and setting/navigation cards. */
internal enum class RuntimeMenuSurfaceRole {
    Outer, Header, Settings, Action, Navigation, RailNavigation,
    Section, Slider, Achievement, SaveSummary, Artwork
}

internal fun runtimeMenuBorder(
    role: RuntimeMenuSurfaceRole,
    scheme: androidx.compose.material3.ColorScheme,
    style: GameMenuLayoutStyle = GameMenuLayoutStyle.SIDEBAR,
    selected: Boolean = false,
    destructive: Boolean = false,
    focused: Boolean = false
): BorderStroke? = when (role) {
    RuntimeMenuSurfaceRole.Section, RuntimeMenuSurfaceRole.Slider,
    RuntimeMenuSurfaceRole.SaveSummary,
    RuntimeMenuSurfaceRole.Artwork -> null
    RuntimeMenuSurfaceRole.Achievement -> BorderStroke(1.dp, scheme.outlineVariant.copy(alpha = 0.55f))
    RuntimeMenuSurfaceRole.Outer -> BorderStroke(1.dp, when (style) {
        GameMenuLayoutStyle.SIDEBAR -> scheme.onSurface.copy(alpha = 0.06f)
        GameMenuLayoutStyle.DASHBOARD -> scheme.outlineVariant.copy(alpha = 0.55f)
        GameMenuLayoutStyle.COMMAND_CENTER -> scheme.outlineVariant.copy(alpha = 0.50f)
        GameMenuLayoutStyle.COMPACT -> scheme.primary.copy(alpha = 0.18f)
    })
    RuntimeMenuSurfaceRole.Header, RuntimeMenuSurfaceRole.Settings,
    RuntimeMenuSurfaceRole.Action -> BorderStroke(1.dp, scheme.onSurface.copy(alpha = 0.05f))
    RuntimeMenuSurfaceRole.Navigation, RuntimeMenuSurfaceRole.RailNavigation -> {
        val rail = role == RuntimeMenuSurfaceRole.RailNavigation
        BorderStroke(if (focused) 2.dp else 1.dp, when {
            focused -> if (rail) scheme.primary.copy(alpha = 0.95f) else scheme.primary
            destructive -> scheme.error.copy(alpha = if (rail) 0.22f else 0.24f)
            selected -> scheme.primary.copy(alpha = 0.30f)
            else -> scheme.outlineVariant.copy(alpha = if (rail) 0.52f else 0.45f)
        })
    }
}

@Composable
private fun Modifier.menuFrame(role: RuntimeMenuSurfaceRole, shape: Shape): Modifier {
    val stroke = runtimeMenuBorder(role, MaterialTheme.colorScheme) ?: return this
    return border(stroke, shape)
}

private data class EmulationMenuPalette(
    val panel: Color,
    val panelSoft: Color,
    val row: Color,
    val border: Color,
    val subtle: Color,
    val textPrimary: Color,
    val textSecondary: Color
)

@Composable
private fun emulationMenuPalette(): EmulationMenuPalette {
    val scheme = MaterialTheme.colorScheme
    return EmulationMenuPalette(
        panel = scheme.surface,
        panelSoft = scheme.surfaceVariant.copy(alpha = 0.60f),
        row = scheme.surfaceVariant.copy(alpha = 0.30f),
        border = scheme.onSurface.copy(alpha = 0.06f),
        subtle = scheme.onSurface.copy(alpha = 0.06f),
        textPrimary = scheme.onSurface,
        textSecondary = scheme.onSurfaceVariant
    )
}

/**
 * Floating toolbar shown above the game when the user invokes the pause UI.
 * Stays compact so it doesn't cover important on-screen UI.
 */
@Composable
fun EmulationQuickBar(
    paused: Boolean,
    quickActionsEnabled: Boolean,
    onPauseToggle: () -> Unit,
    onQuickSave: () -> Unit,
    onQuickLoad: () -> Unit,
    onScreenshot: () -> Unit,
    onOpenMenu: () -> Unit,
    modifier: Modifier = Modifier
) {
    val palette = emulationMenuPalette()
    Surface(
        modifier = modifier.padding(top = 12.dp).themePattern(neonShape(28.dp)),
        shape = neonShape(28.dp),
        color = palette.panel,
        border = BorderStroke(1.dp, palette.border),
        tonalElevation = 4.dp,
        shadowElevation = 12.dp
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 8.dp, vertical = 6.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(4.dp)
        ) {
            QuickBarButton(
                accentIndex = 0,
                icon = if (paused) Icons.Rounded.PlayArrow else Icons.Rounded.Pause,
                contentDescription = stringResource(
                    if (paused) R.string.emulation_resume else R.string.emulation_pause
                ),
                onClick = onPauseToggle,
                palette = palette
            )
            QuickBarButton(
                accentIndex = 1,
                icon = Icons.Rounded.Save,
                contentDescription = stringResource(R.string.emulation_quickbar_quick_save),
                onClick = onQuickSave,
                enabled = quickActionsEnabled,
                palette = palette
            )
            QuickBarButton(
                accentIndex = 2,
                icon = Icons.Rounded.Restore,
                contentDescription = stringResource(R.string.emulation_quickbar_quick_load),
                onClick = onQuickLoad,
                enabled = quickActionsEnabled,
                palette = palette
            )
            QuickBarButton(
                accentIndex = 3,
                icon = Icons.Rounded.CameraAlt,
                contentDescription = stringResource(R.string.emulation_quickbar_screenshot),
                onClick = onScreenshot,
                palette = palette
            )
            QuickBarButton(
                accentIndex = 4,
                icon = Icons.Rounded.Menu,
                contentDescription = stringResource(R.string.emulation_quickbar_open_menu),
                onClick = onOpenMenu,
                palette = palette
            )
        }
    }
}

@Composable
private fun QuickBarButton(
    accentIndex: Int,
    icon: ImageVector,
    contentDescription: String,
    onClick: () -> Unit,
    enabled: Boolean = true,
    palette: EmulationMenuPalette
) {
    val neon = LocalNeonTheme.current
    val shape = if (neon) neonShape(14.dp) else CircleShape
    val accent = neonAccentColor(accentIndex)
    Box(
        modifier = Modifier
            .size(48.dp)
            .controllerFocus(shape = shape, enabled = enabled)
            .clip(shape)
            .background(if (neon) accent.copy(alpha = 0.10f) else palette.row)
            .then(if (neon) Modifier.border(1.dp, accent.copy(alpha = 0.42f), shape) else Modifier)
            .clickable(enabled = enabled, onClick = onClick),
        contentAlignment = Alignment.Center
    ) {
        Icon(
            imageVector = icon,
            contentDescription = contentDescription,
            tint = if (!enabled) {
                palette.textSecondary.copy(alpha = 0.4f)
            } else if (neon) {
                accent
            } else {
                palette.textPrimary
            },
            modifier = Modifier.size(22.dp)
        )
    }
}
@Composable
fun EmulationGameMenu(
    gameTitle: String,
    gameId: String,
    gameIconPath: String?,
    config: VitaCoreConfig,
    cheats: VitaCheatSnapshot,
    cheatsAvailable: Boolean,
    saveStates: SaveStateMenuState,
    paused: Boolean,
    sessionElapsedMs: Long,
    expandHorizontally: Boolean,
    layoutStyle: GameMenuLayoutStyle,
    physicalGamepadConnected: Boolean,
    controlsVisible: Boolean,
    callbacks: EmulationMenuCallbacks,
    modifier: Modifier = Modifier
) {
    val scheme = MaterialTheme.colorScheme
    var selectedTab by remember { mutableStateOf(EmulationMenuTab.Game) }
    val tv = LocalTvUiEnvironment.current.enabled
    ProvideGamepadShoulderActions(onPrevious = { selectedTab = selectedTab.step(-1) }, onNext = { selectedTab = selectedTab.step(1) })
    val effectiveStyle = if (expandHorizontally) layoutStyle else GameMenuLayoutStyle.COMMAND_CENTER
    val compact = effectiveStyle == GameMenuLayoutStyle.COMPACT
    val content: @Composable (Modifier) -> Unit = { contentModifier ->
        MenuScrollableContent(
            gameTitle = gameTitle, gameId = gameId, gameIconPath = gameIconPath,
            config = config, cheats = cheats, cheatsAvailable = cheatsAvailable,
            saveStates = saveStates, paused = paused, sessionElapsedMs = sessionElapsedMs,
            physicalGamepadConnected = physicalGamepadConnected, controlsVisible = controlsVisible,
            callbacks = callbacks, selectedTab = selectedTab,
            horizontalPadding = if (compact) 12.dp else 18.dp,
            compact = compact, modifier = contentModifier
        )
    }
    if (expandHorizontally && effectiveStyle == GameMenuLayoutStyle.SIDEBAR) {
        Row(modifier = modifier.fillMaxHeight(), horizontalArrangement = Arrangement.End,
            verticalAlignment = Alignment.Top) {
            Surface(modifier = Modifier.fillMaxHeight().widthIn(min = 300.dp, max = 420.dp),
                shape = neonShape(28.dp), color = scheme.surface,
                border = runtimeMenuBorder(RuntimeMenuSurfaceRole.Outer, scheme, effectiveStyle)) {
                Box(Modifier.fillMaxSize()) {
                    content(Modifier)
                    if (LocalNeonTheme.current) NeonCrtOverlay()
                }
            }
            Spacer(Modifier.width(12.dp))
            // From a sofa an icon alone does not tell what a tab holds.
            MenuVerticalTabs(selectedTab, { selectedTab = it }, iconOnly = !tv, inPanel = false,
                modifier = Modifier.fillMaxHeight().then(if (tv) Modifier.width(TV_RAIL_WIDTH) else Modifier.width(74.dp)), onClose = callbacks.onCloseMenu)
        }
        return
    }
    val shape = if (!expandHorizontally) neonShapeCorners(topStart = 24.dp, topEnd = 24.dp) else when (effectiveStyle) {
        GameMenuLayoutStyle.DASHBOARD -> neonShape(24.dp)
        GameMenuLayoutStyle.COMMAND_CENTER -> neonShapeCorners(topStart = 30.dp, topEnd = 30.dp, bottomStart = 18.dp, bottomEnd = 18.dp)
        GameMenuLayoutStyle.COMPACT -> neonShape(18.dp)
        GameMenuLayoutStyle.SIDEBAR -> neonShape(28.dp)
    }
    Surface(
        modifier = modifier.then(if (!expandHorizontally) Modifier.fillMaxWidth().fillMaxHeight(0.9f)
            else when (effectiveStyle) {
                GameMenuLayoutStyle.DASHBOARD -> Modifier.fillMaxHeight().fillMaxWidth(0.94f)
                GameMenuLayoutStyle.COMMAND_CENTER -> Modifier.fillMaxHeight().fillMaxWidth(0.96f)
                GameMenuLayoutStyle.COMPACT -> Modifier.fillMaxHeight().widthIn(min = 300.dp, max = 352.dp)
                GameMenuLayoutStyle.SIDEBAR -> Modifier.fillMaxHeight().widthIn(min = 470.dp, max = 506.dp)
            }),
        shape = shape,
        color = scheme.surface,
        border = runtimeMenuBorder(RuntimeMenuSurfaceRole.Outer, scheme, effectiveStyle),
        tonalElevation = 0.dp,
        shadowElevation = when (effectiveStyle) {
            GameMenuLayoutStyle.DASHBOARD -> 12.dp
            GameMenuLayoutStyle.COMMAND_CENTER -> 14.dp
            else -> 10.dp
        }
    ) {
        Box(Modifier.fillMaxSize()) {
            if (effectiveStyle == GameMenuLayoutStyle.DASHBOARD) {
                Row(Modifier.fillMaxSize()) {
                    MenuVerticalTabs(selectedTab, { selectedTab = it }, iconOnly = false,
                        modifier = Modifier.width(196.dp).fillMaxHeight(), onClose = callbacks.onCloseMenu)
                    content(Modifier.weight(1f))
                }
            } else {
                Column(Modifier.fillMaxSize()) {
                    if (!expandHorizontally) SheetHandle()
                    MenuTabs(selectedTab, { selectedTab = it }, iconOnly = compact, onClose = callbacks.onCloseMenu)
                    if (!compact) HorizontalDivider(color = scheme.outlineVariant.copy(alpha = 0.45f))
                    content(Modifier.weight(1f))
                }
            }
            if (LocalNeonTheme.current) NeonCrtOverlay()
        }
    }
}

@Composable
private fun MenuScrollableContent(
    gameTitle: String,
    gameId: String,
    gameIconPath: String?,
    config: VitaCoreConfig,
    cheats: VitaCheatSnapshot,
    cheatsAvailable: Boolean,
    saveStates: SaveStateMenuState,
    paused: Boolean,
    sessionElapsedMs: Long,
    physicalGamepadConnected: Boolean,
    controlsVisible: Boolean,
    callbacks: EmulationMenuCallbacks,
    selectedTab: EmulationMenuTab,
    horizontalPadding: Dp,
    modifier: Modifier = Modifier,
    compact: Boolean = false
) {
    val saveActionFocus = remember { FocusRequester() }
    val scroll = key(selectedTab) { rememberScrollState() } // every tab starts at its top
    val scrolling = if (LocalTvUiEnvironment.current.enabled) TvBringIntoView else LocalBringIntoViewSpec.current
    CompositionLocalProvider(LocalBringIntoViewSpec provides scrolling) { Column(modifier = modifier.fillMaxSize().tvPane(selectedTab)) {
    Column(
        modifier = Modifier
            .fillMaxWidth()
            // fill = false: the footer sits right under short content and is pinned to the
            // bottom only once the content needs to scroll.
            .weight(1f, fill = false)
            .verticalScroll(scroll)
            .padding(
                start = horizontalPadding,
                end = horizontalPadding,
                top = if (compact) 12.dp else 18.dp,
                bottom = if (compact) 12.dp else 18.dp
            ),
        verticalArrangement = Arrangement.spacedBy(if (compact) 10.dp else 16.dp)
    ) {
        MenuHeader(
            gameTitle = gameTitle,
            gameId = gameId,
            gameIconPath = gameIconPath,
            sessionElapsedMs = sessionElapsedMs
        )
        MenuTopActions(paused = paused, callbacks = callbacks)
        CompositionLocalProvider(LocalMenuScrollInset provides horizontalPadding) {
        MenuSelectedContent(
            selectedTab = selectedTab,
            gameId = gameId,
            config = config,
            cheats = cheats,
            cheatsAvailable = cheatsAvailable,
            saveStates = saveStates,
            physicalGamepadConnected = physicalGamepadConnected,
            controlsVisible = controlsVisible,
            callbacks = callbacks,
            saveActionFocus = saveActionFocus
        )
        }
    }
    if (selectedTab == EmulationMenuTab.SaveStates) {
        // Fixed footer outside the scrolling column so Save/Load/Delete never need a scroll to be reached.
        SaveStateActionBar(
            saveStates = saveStates,
            callbacks = callbacks,
            saveActionFocus = saveActionFocus,
            horizontalPadding = horizontalPadding
        )
    }
    } }
}

@Composable
private fun MenuSelectedContent(
    selectedTab: EmulationMenuTab,
    gameId: String,
    config: VitaCoreConfig,
    cheats: VitaCheatSnapshot,
    cheatsAvailable: Boolean,
    saveStates: SaveStateMenuState,
    physicalGamepadConnected: Boolean,
    controlsVisible: Boolean,
    callbacks: EmulationMenuCallbacks,
    saveActionFocus: FocusRequester
) {
    Column(
        modifier = Modifier.fillMaxWidth(),
        verticalArrangement = Arrangement.spacedBy(16.dp)
    ) {
        when (selectedTab) {
            EmulationMenuTab.Game -> GameTab(
                gameId = gameId,
                config = config,
                callbacks = callbacks
            )
            EmulationMenuTab.SaveStates -> SaveStatesTab(
                gameId = gameId,
                saveStates = saveStates,
                callbacks = callbacks,
                saveActionFocus = saveActionFocus
            )
            EmulationMenuTab.Controls -> ControlsTab(config = config, controlsVisible = controlsVisible, callbacks = callbacks)
            EmulationMenuTab.Display -> DisplayTab(config = config, callbacks = callbacks)
            EmulationMenuTab.Shaders -> RetroArchShaderFeaturePanel(
                context = RetroArchShaderUiContext.IN_GAME,
                titleId = gameId
            )
            EmulationMenuTab.Cheats -> if (cheatsAvailable) CheatsTab(gameId = gameId, cheats = cheats, callbacks = callbacks)
            EmulationMenuTab.System -> SystemTab(config = config, callbacks = callbacks)
            EmulationMenuTab.Achievements -> AchievementsTab(gameId = gameId)
            EmulationMenuTab.Gamepad -> GamepadTab(
                config = config,
                physicalGamepadConnected = physicalGamepadConnected,
                callbacks = callbacks
            )
        }
        Spacer(modifier = Modifier.height(2.dp))
    }
}

/** The tab beside this one, for the shoulder buttons of a gamepad. */
private fun EmulationMenuTab.step(by: Int): EmulationMenuTab =
    EmulationMenuTab.entries.let { it[(ordinal + by + it.size) % it.size] }

private enum class EmulationMenuTab {
    Game,
    SaveStates,
    Controls,
    Display,
    Shaders,
    Cheats,
    System,
    Achievements,
    Gamepad
}

@Composable
private fun GameTab(
    gameId: String,
    config: VitaCoreConfig,
    callbacks: EmulationMenuCallbacks
) {
    MenuTopAction(
        icon = Icons.AutoMirrored.Rounded.MenuBook,
        text = stringResource(R.string.guide_open),
        onClick = callbacks.onOpenGuide,
        modifier = Modifier.fillMaxWidth()
    )
    MenuSection(title = stringResource(R.string.stats_title), subtitle = "", badge = null) {
        com.sbro.emucorev.ui.settings.PerformanceStatsSettingsSection(compact = true, showTitle = false, titleId = gameId,
            scrollBleed = LocalMenuScrollInset.current,
            textPrimary = emulationMenuPalette().textPrimary, textSecondary = emulationMenuPalette().textSecondary,
            rowBackground = emulationMenuPalette().row)
    }
    MenuSection(
        title = stringResource(R.string.emulation_menu_section_now),
        subtitle = stringResource(R.string.emulation_menu_section_now_desc),
        badge = null
    ) {
        MenuSliderRow(
            label = stringResource(R.string.settings_core_audio_volume_label),
            help = stringResource(R.string.settings_help_audio_volume),
            value = config.audioVolume.toFloat(),
            valueText = { "${it.roundToInt()}%" },
            valueRange = 0f..100f,
            steps = 19,
            onValueChange = { callbacks.onAudioVolume(it.roundToInt()) }
        )
    }
}

@Composable
private fun CheatsTab(gameId: String, cheats: VitaCheatSnapshot, callbacks: EmulationMenuCallbacks) {
    val palette = emulationMenuPalette()
    val groups = remember(cheats.cheats) {
        indexCheatEntries(cheats.cheats).groupBy { it.entry.category() }
            .toSortedMap(compareBy { it.ordinal })
    }
    val packsBusy = EmulationCheatsSection(gameId, cheats, callbacks.onCheatsReload)
    MenuSection(
        title = stringResource(R.string.emulation_menu_section_cheats),
        subtitle = stringResource(R.string.emulation_menu_section_cheats_desc),
    ) {
        MenuToggleRow(
            label = stringResource(R.string.emulation_cheats_master),
            help = stringResource(R.string.cheat_manager_enable_desc),
            checked = cheats.masterEnabled,
            enabled = !packsBusy,
            onCheckedChange = callbacks.onCheatsMaster
        )
        if (!cheats.masterEnabled) {
            Text(
                text = stringResource(R.string.emulation_cheats_disabled_hint),
                style = MaterialTheme.typography.bodySmall,
                color = palette.textSecondary
            )
        }
        if (cheats.cheats.isEmpty()) {
            Text(
                text = stringResource(R.string.emulation_cheats_empty),
                style = MaterialTheme.typography.bodyMedium,
                color = palette.textPrimary
            )
            Text(
                text = stringResource(R.string.emulation_cheats_empty_desc),
                style = MaterialTheme.typography.bodySmall,
                color = palette.textSecondary
            )
        } else {
            groups.forEach { (category, entries) ->
                Text(
                    text = stringResource(category.titleRes),
                    style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.ExtraBold),
                    color = MaterialTheme.colorScheme.primary,
                    modifier = Modifier.padding(start = 4.dp, top = 4.dp)
                )
                entries.forEach { row ->
                    val cheat = row.entry
                    MenuToggleRow(
                        label = cheat.name,
                        // A cheat explains itself by its name: its pack brings no text.
                        help = null,
                        checked = cheat.enabled && !cheat.broken,
                        enabled = cheats.masterEnabled && !packsBusy && !cheat.broken,
                        badge = if (cheat.broken) MenuBadge.Broken else null,
                        onCheckedChange = { enabled ->
                            callbacks.onCheatToggle(cheatPackFingerprint(cheats), row.sourceIndex, enabled)
                        }
                    )
                }
                val runnableEntries = entries.filterNot { it.entry.broken }
                MenuToggleRow(
                    label = stringResource(R.string.emulation_cheats_group_enable),
                    help = null,
                    checked = runnableEntries.isNotEmpty() && runnableEntries.all { it.entry.enabled },
                    enabled = cheats.masterEnabled && !packsBusy && runnableEntries.isNotEmpty(),
                    onCheckedChange = { enabled ->
                        callbacks.onCheatsGroupToggle(cheatPackFingerprint(cheats), runnableEntries.map { it.sourceIndex }, enabled)
                    }
                )
            }
        }
        MenuActionRow(
            icon = Icons.Rounded.FileOpen,
            title = stringResource(R.string.emulation_cheats_import),
            subtitle = stringResource(R.string.emulation_cheats_import_desc),
            enabled = !packsBusy,
            onClick = callbacks.onCheatsImport
        )
    }
}

@Composable
private fun ControlsTab(config: VitaCoreConfig, controlsVisible: Boolean, callbacks: EmulationMenuCallbacks) {
    if (touchSettingsShown()) MenuSection(
        title = stringResource(R.string.emulation_menu_section_touch),
        subtitle = stringResource(R.string.emulation_menu_section_touch_desc),
    ) {
        MenuActionRow(
            icon = Icons.Rounded.Edit,
            title = stringResource(R.string.emulation_menu_edit_controls),
            subtitle = stringResource(R.string.emulation_menu_edit_controls_desc),
            onClick = callbacks.onEditControls
        )
        MenuActionRow(
            icon = Icons.Rounded.SportsEsports,
            title = stringResource(R.string.rear_touch_title),
            subtitle = stringResource(R.string.rear_touch_desc),
            onClick = callbacks.onRearTouchSettings
        )
        val context = LocalContext.current
        val preferences = remember(context) { ControlPreferences(context) }
        val edgeHandle by preferences.gameMenuHandleSettings.collectAsState(initial = preferences.currentGameMenuHandleSettings)
        MenuToggleRow(
            label = stringResource(R.string.game_menu_edge_handle),
            help = stringResource(R.string.game_menu_edge_handle_help),
            checked = edgeHandle.enabled,
            onCheckedChange = callbacks.onEdgeHandleChange
        )
        MenuActionRow(
            icon = if (controlsVisible) Icons.Rounded.VisibilityOff else Icons.Rounded.Visibility,
            title = stringResource(
                if (controlsVisible) R.string.emulation_menu_hide_controls
                else R.string.emulation_menu_show_controls
            ),
            subtitle = stringResource(R.string.emulation_menu_controls_desc),
            onClick = callbacks.onControlsVisibility
        )
        MenuActionRow(
            icon = Icons.Rounded.Refresh,
            title = stringResource(R.string.emulation_menu_reset_overlay),
            subtitle = stringResource(R.string.emulation_menu_reset_overlay_desc),
            onClick = callbacks.onResetOverlay
        )
        MenuToggleRow(
            label = stringResource(R.string.settings_show_touch_switch),
            help = stringResource(R.string.settings_help_show_touch_switch),
            checked = config.overlayShowTouchSwitch,
            onCheckedChange = callbacks.onTouchSwitch
        )
        val throughChoices = listOf(null, true, false)
        MenuChipRow(
            label = stringResource(R.string.controls_touch_through),
            help = stringResource(R.string.controls_touch_through_desc),
            selected = throughChoices.indexOf(callbacks.touchThroughOverride),
            options = throughChoices.mapIndexed { index, choice -> index to stringResource(touchThroughLabel(choice)) },
            onSelected = { callbacks.onTouchThrough(throughChoices[it]) }
        )
        MenuSliderRow(
            label = stringResource(R.string.settings_core_overlay_scale_label),
            help = stringResource(R.string.settings_help_overlay_scale),
            value = config.overlayScale,
            valueText = { stringResource(R.string.settings_core_overlay_scale_value, it) },
            valueRange = 0.5f..2f,
            steps = 14,
            onValueChange = callbacks.onOverlayScale
        )
        MenuSliderRow(
            label = stringResource(R.string.settings_core_overlay_opacity_label),
            help = stringResource(R.string.settings_help_overlay_opacity),
            value = config.overlayOpacity.toFloat(),
            valueText = { stringResource(R.string.settings_core_overlay_opacity_value, it.roundToInt()) },
            valueRange = 10f..100f,
            steps = 8,
            onValueChange = { callbacks.onOverlayOpacity(it.roundToInt()) }
        )
    }
    MenuSection(
        title = stringResource(R.string.settings_keyboard_mouse_section),
        subtitle = stringResource(R.string.settings_keyboard_mouse_game_desc),
        badge = null
    ) {
        MenuActionRow(
            icon = Icons.Rounded.Keyboard,
            title = stringResource(R.string.settings_keyboard_mapping_title),
            subtitle = stringResource(R.string.settings_mouse_mapping_desc),
            onClick = callbacks.onOpenKeyboardMouseSettings
        )
    }
}

@Composable
private fun DisplayTab(config: VitaCoreConfig, callbacks: EmulationMenuCallbacks) {
    rememberSecondaryDisplay()?.let { SecondaryDisplaySettingsRows(it) }
    // Only options the running session can apply immediately are offered (see LiveGraphicsSettings).
    val live = remember(callbacks.liveResolutionLimit) {
        LiveGraphicsSettings.liveOptions(LiveGraphicsSettings.capabilities(callbacks.liveResolutionLimit))
    }
    MenuSection(
        title = stringResource(R.string.emulation_menu_section_display),
        subtitle = "",
        badge = null
    ) {
        if (LiveGraphicsSettings.Option.RESOLUTION in live) {
            MenuChipRow(
                label = stringResource(R.string.settings_core_resolution_label),
                help = stringResource(R.string.settings_help_resolution),
                selected = LiveGraphicsSettings.resolutionIndex(LiveGraphicsSettings.displayedResolution(
                    config.resolutionMultiplier, callbacks.liveResolution, callbacks.liveResolutionLimit)),
                options = LiveGraphicsSettings.resolutionChoices(callbacks.liveResolutionLimit).map {
                    LiveGraphicsSettings.resolutionIndex(it) to LiveGraphicsSettings.formatResolution(it)
                },
                enabled = !callbacks.resolutionApplying,
                onSelected = { callbacks.onResolutionMultiplier(LiveGraphicsSettings.resolutionAtIndex(it)) }
            )
            if (callbacks.resolutionApplying) {
                // The switch waits for a frame boundary and rebuilds the render targets: show that it is working.
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    CircularProgressIndicator(modifier = Modifier.size(16.dp), strokeWidth = 2.dp)
                    Text(stringResource(R.string.emulation_menu_resolution_applying), style = MaterialTheme.typography.bodySmall)
                }
            }
        }
        if (LiveGraphicsSettings.Option.SCREEN_FILTER in live) {
            MenuChipRow(
                label = stringResource(R.string.settings_core_screen_filter_label),
                help = stringResource(R.string.settings_help_screen_filter),
                selected = LiveGraphicsSettings.screenFilters.indexOf(config.screenFilter)
                    .takeIf { it >= 0 && callbacks.screenFilterMask and (1 shl it) != 0 }
                    ?: LiveGraphicsSettings.screenFilters.indexOf(LiveGraphicsSettings.DEFAULT_SCREEN_FILTER),
                options = LiveGraphicsSettings.screenFilters.mapIndexedNotNull { index, filter ->
                    (index to filter).takeIf { callbacks.screenFilterMask and (1 shl index) != 0 }
                },
                onSelected = { callbacks.onScreenFilter(LiveGraphicsSettings.screenFilters[it]) }
            )
        }
        if (LiveGraphicsSettings.Option.FRAME_GENERATION in live) {
            val modes = listOf<String?>(null) + LiveGraphicsSettings.frameGenerationModes
            MenuChipRow(
                label = stringResource(R.string.settings_frame_generation),
                help = stringResource(R.string.settings_help_frame_generation),
                selected = modes.indexOf(callbacks.frameGenerationOverride),
                options = modes.mapIndexed { index, mode -> index to stringResource(frameGenerationLabel(mode)) },
                onSelected = { callbacks.onFrameGeneration(modes[it]) }
            )
        }
        MenuToggleRow(
            label = stringResource(R.string.settings_stretch_display_area),
            help = stringResource(R.string.settings_help_stretch_display),
            checked = config.stretchDisplayArea,
            onCheckedChange = callbacks.onStretchDisplay
        )
    }

    MenuSection(
        title = stringResource(R.string.emulation_menu_section_performance),
        subtitle = "",
    ) {
        MenuSliderRow(
            label = stringResource(R.string.settings_frame_limit),
            help = stringResource(R.string.settings_help_frame_limit),
            value = FrameLimit.toSlider(config.frameLimit),
            valueText = {
                val limit = FrameLimit.fromSlider(it)
                if (limit == FrameLimit.AUTO) stringResource(R.string.settings_frame_limit_auto)
                else stringResource(R.string.settings_frame_limit_value, FrameLimit.normalize(limit))
            },
            valueRange = FrameLimit.sliderRange,
            steps = FrameLimit.SLIDER_STEPS,
            onValueChange = { callbacks.onFrameLimit(FrameLimit.fromSlider(it)) }
        )
        if (callbacks.frameRate.available) {
            MenuFrameRateRow(state = callbacks.frameRate, onSelected = callbacks.onFrameRateMode)
        }
        MenuToggleRow(
            label = stringResource(R.string.settings_core_shader_compilation_notice),
            help = stringResource(R.string.settings_help_shader_compilation_notice),
            checked = config.showCompileShaders,
            onCheckedChange = callbacks.onShowShaderNotice
        )
    }
}

@Composable
private fun SystemTab(config: VitaCoreConfig, callbacks: EmulationMenuCallbacks) {
    MenuSection(
        title = stringResource(R.string.emulation_menu_section_system),
        subtitle = "",
        badge = null
    ) {
        MenuToggleRow(
            label = stringResource(R.string.settings_pstv_mode),
            help = stringResource(R.string.settings_help_pstv_mode),
            subtitle = stringResource(R.string.emulation_menu_next_launch),
            checked = config.pstvMode,
            onCheckedChange = callbacks.onPstvMode
        )
    }
}

@Composable
private fun SaveStatesTab(
    gameId: String,
    saveStates: SaveStateMenuState,
    callbacks: EmulationMenuCallbacks,
    saveActionFocus: FocusRequester
) {
    val palette = emulationMenuPalette()
    val slotOrder = SaveStateRepository.SLOT_ORDER
    val selectedIndex = slotOrder.indexOf(saveStates.selectedSlot).coerceAtLeast(0)
    val selected = slotOrder[selectedIndex]
    val slot = saveStates.slots.firstOrNull { it.slot == selected }
    val hasState = slot?.exists == true
    // While a state is saved or loaded the buttons keep their look and only the pressed one shows the progress;
    // the callbacks take no second action meanwhile.
    val ready = saveStates.canInteract
    val statusText = if (slot?.exists == true && slot.unsupported) {
        stringResource(R.string.savestate_unsupported_version)
    } else if (slot?.exists == true) {
        stringResource(R.string.emulation_savestate_saved_at, formatSaveStateDate(slot.timestamp))
    } else {
        stringResource(R.string.emulation_savestate_empty)
    }

    Column(modifier = Modifier,
        verticalArrangement = Arrangement.spacedBy(12.dp)) {
        Surface(modifier = Modifier.fillMaxWidth().focusFrame(neonShape(16.dp)).clip(neonShape(16.dp)).clickable {
                // Empty slot: save right away (same path as the Save button). Filled slot: never overwrite or
                // load implicitly, just move focus to the always-visible action bar.
                if (!hasState) callbacks.onSaveStateSave(selected)
                else { val _ = runCatching { saveActionFocus.requestFocus() } }
            }, shape = neonShape(16.dp), color = palette.panelSoft,
            border = runtimeMenuBorder(RuntimeMenuSurfaceRole.SaveSummary, MaterialTheme.colorScheme)) {
            Column(modifier = Modifier.padding(horizontal = 16.dp, vertical = 12.dp),
                verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                Text(text = stringResource(R.string.emulation_menu_section_savestates),
                    style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.Bold),
                    color = palette.textPrimary, modifier = Modifier.weight(1f))
                SaveStateSlotSwitcher(
                    label = if (selected == SaveStateRepository.QUICK_SLOT) saveStateSlotLabel(selected) else selected.toString(),
                    canGoPrevious = selectedIndex > 0 && ready,
                    canGoNext = selectedIndex < slotOrder.lastIndex && ready,
                    onPrevious = { callbacks.onSaveStateSlotSelected(slotOrder[selectedIndex - 1]) },
                    onNext = { callbacks.onSaveStateSlotSelected(slotOrder[selectedIndex + 1]) }
                )
            }
            SaveStatePreview(slot = slot, contentDescription = saveStateSlotLabel(selected))
            Text(text = statusText,
                style = MaterialTheme.typography.bodySmall,
                color = palette.textSecondary, modifier = Modifier.fillMaxWidth())
            }
        }
        SaveStateAutomationSection(gameId, enabled = ready)
    }
}

/** Save / Load / Delete footer of the save-state panel; lives outside the scrolling content. */
@Composable
private fun SaveStateActionBar(
    saveStates: SaveStateMenuState,
    callbacks: EmulationMenuCallbacks,
    saveActionFocus: FocusRequester,
    horizontalPadding: Dp
) {
    val slotOrder = SaveStateRepository.SLOT_ORDER
    val selected = slotOrder[slotOrder.indexOf(saveStates.selectedSlot).coerceAtLeast(0)]
    val selectedSlot = saveStates.slots.firstOrNull { it.slot == selected }
    val hasState = selectedSlot?.exists == true
    // While a state is saved or loaded the buttons keep their look and only the pressed one shows the progress;
    // the callbacks take no second action meanwhile.
    val ready = saveStates.canInteract
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = horizontalPadding, vertical = 10.dp),
        horizontalArrangement = Arrangement.spacedBy(12.dp)
    ) {
        SaveStateActionButton(
            icon = Icons.Rounded.Save,
            contentDescription = stringResource(R.string.emulation_savestate_save_action),
            enabled = ready,
            showProgress = saveStates.busy && saveStates.busySaving,
            onClick = { callbacks.onSaveStateSave(selected) },
            modifier = Modifier.weight(1f).focusRequester(saveActionFocus)
        )
        SaveStateActionButton(
            icon = Icons.Rounded.Restore,
            contentDescription = stringResource(R.string.emulation_savestate_load_action),
            enabled = hasState && selectedSlot.unsupported != true && ready,
            showProgress = saveStates.busyLoading,
            onClick = { callbacks.onSaveStateLoad(selected) },
            modifier = Modifier.weight(1f)
        )
        if (hasState) {
            SaveStateDeleteButton(
                enabled = ready,
                onClick = { callbacks.onSaveStateDelete(selected) }
            )
        }
    }
}

@Composable
internal fun SaveStateAutomationSection(gameId: String, enabled: Boolean = true) {
    val context = LocalContext.current
    val preferences = remember(context, gameId) { SaveStateAutomationPreferences(context, gameId) }
    val settings by preferences.settings.collectAsState()
    DisposableEffect(preferences) { onDispose { preferences.close() } }
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        MenuToggleRow(label = stringResource(R.string.emulation_auto_save_on_exit),
            help = stringResource(R.string.emulation_auto_save_on_exit_desc),
            subtitle = stringResource(R.string.emulation_auto_save_on_exit_desc),
            checked = settings.autoSaveOnExit, enabled = enabled && gameId.isNotBlank(),
            onCheckedChange = preferences::setAutoSaveOnExit)
        MenuToggleRow(label = stringResource(R.string.emulation_auto_load_on_start),
            help = stringResource(R.string.emulation_auto_load_on_start_desc),
            subtitle = stringResource(R.string.emulation_auto_load_on_start_desc),
            checked = settings.autoLoadOnStart, enabled = enabled && gameId.isNotBlank(),
            onCheckedChange = preferences::setAutoLoadOnStart)
    }
}

@Composable
private fun SaveStateSlotSwitcher(
    label: String,
    canGoPrevious: Boolean,
    canGoNext: Boolean,
    onPrevious: () -> Unit,
    onNext: () -> Unit
) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        IconButton(
            onClick = onPrevious,
            enabled = canGoPrevious,
            colors = IconButtonDefaults.iconButtonColors(contentColor = MaterialTheme.colorScheme.primary)
        ) {
            Icon(
                imageVector = Icons.AutoMirrored.Rounded.KeyboardArrowLeft,
                contentDescription = stringResource(R.string.common_previous)
            )
        }
        Text(
            text = label,
            style = MaterialTheme.typography.titleMedium.copy(fontWeight = FontWeight.ExtraBold),
            color = MaterialTheme.colorScheme.primary,
            textAlign = TextAlign.Center,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier.padding(horizontal = 4.dp)
        )
        IconButton(
            onClick = onNext,
            enabled = canGoNext,
            colors = IconButtonDefaults.iconButtonColors(contentColor = MaterialTheme.colorScheme.primary)
        ) {
            Icon(
                imageVector = Icons.AutoMirrored.Rounded.KeyboardArrowRight,
                contentDescription = stringResource(R.string.common_next)
            )
        }
    }
}

@Composable
private fun SaveStateActionButton(
    icon: ImageVector,
    contentDescription: String,
    enabled: Boolean,
    showProgress: Boolean = false,
    onClick: () -> Unit,
    modifier: Modifier = Modifier
) {
    val palette = emulationMenuPalette()
    val shape = neonShape(18.dp)
    Surface(
        modifier = modifier
            .fillMaxWidth()
            .controllerFocus(shape = shape, enabled = enabled)
            .clip(shape)
            .clickable(enabled = enabled, onClick = onClick),
        shape = shape,
        color = if (enabled) {
            MaterialTheme.colorScheme.primaryContainer.copy(alpha = 0.42f)
        } else {
            palette.row
        },
        border = runtimeMenuBorder(RuntimeMenuSurfaceRole.Action, MaterialTheme.colorScheme)
    ) {
        Box(modifier = Modifier.fillMaxWidth().padding(vertical = 16.dp), contentAlignment = Alignment.Center) {
            if (showProgress) CircularProgressIndicator(modifier = Modifier.size(20.dp), strokeWidth = 2.dp,
                color = MaterialTheme.colorScheme.primary)
            else Icon(
                imageVector = icon,
                contentDescription = contentDescription,
                tint = if (enabled) MaterialTheme.colorScheme.primary else palette.textSecondary.copy(alpha = 0.42f),
                modifier = Modifier.size(22.dp)
            )
        }
    }
}

@Composable
private fun SaveStateDeleteButton(enabled: Boolean, onClick: () -> Unit) {
    val palette = emulationMenuPalette()
    val shape = neonShape(16.dp)
    Surface(
        modifier = Modifier
            .size(52.dp)
            .controllerFocus(shape = shape, enabled = enabled)
            .clip(shape)
            .clickable(enabled = enabled, onClick = onClick),
        shape = shape,
        color = if (enabled) {
            MaterialTheme.colorScheme.error.copy(alpha = 0.12f)
        } else {
            palette.row
        },
        border = BorderStroke(
            1.dp,
            if (enabled) {
                MaterialTheme.colorScheme.error.copy(alpha = 0.26f)
            } else {
                palette.border
            }
        )
    ) {
        Box(modifier = Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
            Icon(
                imageVector = Icons.Rounded.DeleteOutline,
                contentDescription = stringResource(R.string.emulation_savestate_delete_action),
                tint = if (enabled) MaterialTheme.colorScheme.error else palette.textSecondary.copy(alpha = 0.42f),
                modifier = Modifier.size(22.dp)
            )
        }
    }
}

@Composable
private fun saveStateSlotLabel(slot: Int): String =
    if (slot == SaveStateRepository.QUICK_SLOT) {
        stringResource(R.string.emulation_savestate_quick_label)
    } else {
        stringResource(R.string.emulation_savestate_slot_label, slot)
    }

private fun formatSaveStateDate(timestamp: Long): String {
    if (timestamp <= 0L) return ""
    return java.text.SimpleDateFormat("yyyy-MM-dd HH:mm", java.util.Locale.getDefault())
        .format(java.util.Date(timestamp))
}

private fun formatSaveStateSize(bytes: Long): String {
    if (bytes <= 0L) return "0 B"
    val units = listOf("B", "KB", "MB", "GB")
    var value = bytes.toDouble()
    var index = 0
    while (value >= 1024.0 && index < units.lastIndex) {
        value /= 1024.0
        index++
    }
    return if (index == 0) "${value.toLong()} ${units[index]}"
    else String.format(java.util.Locale.US, "%.1f %s", value, units[index])
}

@Composable
private fun GamepadTab(
    config: VitaCoreConfig,
    physicalGamepadConnected: Boolean,
    callbacks: EmulationMenuCallbacks
) {
    MenuSection(
        title = stringResource(R.string.emulation_menu_section_gamepad),
        subtitle = if (physicalGamepadConnected) {
            stringResource(R.string.emulation_menu_section_gamepad_desc)
        } else {
            stringResource(R.string.emulation_menu_section_gamepad_disconnected)
        },
        badge = null
    ) {
        MenuActionRow(
            icon = Icons.Rounded.Gamepad,
            title = stringResource(R.string.settings_gamepad_mapping_title),
            subtitle = stringResource(R.string.settings_gamepad_mapping_game_desc),
            onClick = callbacks.onOpenGamepadMapping,
            enabled = physicalGamepadConnected
        )
        MenuSliderRow(
            label = stringResource(R.string.settings_gamepad_deadzone),
            help = stringResource(R.string.settings_help_gamepad_deadzone),
            value = config.gamepadDeadzone,
            valueText = { stringResource(R.string.settings_gamepad_percent_value, (it * 100f).roundToInt()) },
            valueRange = 0f..0.45f,
            steps = 8,
            enabled = physicalGamepadConnected,
            onValueChange = { callbacks.onGamepadDeadzone((it * 100f).roundToInt() / 100f) }
        )
        MenuSliderRow(
            label = stringResource(R.string.settings_core_analog_multiplier_label),
            help = stringResource(R.string.settings_help_analog_multiplier),
            value = config.analogMultiplier,
            valueText = { stringResource(R.string.settings_core_analog_multiplier_value, it) },
            valueRange = 0.5f..2f,
            steps = 14,
            enabled = physicalGamepadConnected,
            onValueChange = { callbacks.onGamepadAnalogMultiplier((it * 10f).roundToInt() / 10f) }
        )
        MenuSliderRow(
            label = stringResource(R.string.settings_gamepad_trigger_threshold),
            help = stringResource(R.string.settings_help_gamepad_trigger_threshold),
            value = config.gamepadTriggerThreshold,
            valueText = { stringResource(R.string.settings_gamepad_percent_value, (it * 100f).roundToInt()) },
            valueRange = 0f..0.9f,
            steps = 8,
            enabled = physicalGamepadConnected,
            onValueChange = { callbacks.onGamepadTriggerThreshold((it * 100f).roundToInt() / 100f) }
        )
        MenuChipRow(
            label = stringResource(R.string.settings_gamepad_button_profile),
            help = stringResource(R.string.settings_help_gamepad_button_profile),
            selected = when (config.gamepadButtonProfile) {
                VitaCoreConfig.GAMEPAD_PROFILE_SWAP_CROSS_CIRCLE -> 1
                VitaCoreConfig.GAMEPAD_PROFILE_NINTENDO_FACE -> 2
                else -> 0
            },
            options = listOf(
                0 to stringResource(R.string.settings_gamepad_profile_standard),
                1 to stringResource(R.string.settings_gamepad_profile_swap_cross_circle),
                2 to stringResource(R.string.settings_gamepad_profile_nintendo_face)
            ),
            enabled = physicalGamepadConnected,
            onSelected = { value ->
                callbacks.onGamepadButtonProfile(
                    when (value) {
                        1 -> VitaCoreConfig.GAMEPAD_PROFILE_SWAP_CROSS_CIRCLE
                        2 -> VitaCoreConfig.GAMEPAD_PROFILE_NINTENDO_FACE
                        else -> VitaCoreConfig.GAMEPAD_PROFILE_STANDARD
                    }
                )
            }
        )
        MenuToggleRow(
            label = stringResource(R.string.settings_vibration_enable),
            help = stringResource(R.string.settings_help_vibration_enable),
            checked = config.gamepadVibration,
            onCheckedChange = callbacks.onGamepadVibration
        )
        MenuSliderRow(
            label = stringResource(R.string.settings_vibration_strength),
            help = stringResource(R.string.settings_help_vibration_strength),
            value = config.gamepadVibrationStrength.toFloat(),
            valueText = { stringResource(R.string.settings_gamepad_percent_value, it.roundToInt()) },
            valueRange = 0f..100f,
            steps = 19,
            enabled = config.gamepadVibration,
            onValueChange = { callbacks.onGamepadVibrationStrength(it.roundToInt().coerceIn(0, 100)) }
        )
        MenuToggleRow(
            label = stringResource(R.string.settings_device_vibration_fallback),
            help = stringResource(R.string.settings_help_device_vibration_fallback),
            checked = config.deviceVibrationFallback,
            enabled = config.gamepadVibration,
            onCheckedChange = callbacks.onDeviceVibrationFallback
        )
        MenuToggleRow(
            label = stringResource(R.string.settings_gamepad_swap_sticks),
            help = stringResource(R.string.settings_help_gamepad_swap_sticks),
            checked = config.gamepadSwapSticks,
            enabled = physicalGamepadConnected,
            onCheckedChange = callbacks.onGamepadSwapSticks
        )
        MenuToggleRow(
            label = stringResource(R.string.settings_gamepad_invert_left_y),
            help = stringResource(R.string.settings_help_gamepad_invert_y),
            checked = config.gamepadInvertLeftY,
            enabled = physicalGamepadConnected,
            onCheckedChange = callbacks.onGamepadInvertLeftY
        )
        MenuToggleRow(
            label = stringResource(R.string.settings_gamepad_invert_right_y),
            help = stringResource(R.string.settings_help_gamepad_invert_y),
            checked = config.gamepadInvertRightY,
            enabled = physicalGamepadConnected,
            onCheckedChange = callbacks.onGamepadInvertRightY
        )
    }
}

@Composable
private fun AchievementsTab(gameId: String) {
    val context = LocalContext.current
    val repository = remember { TrophyRepository() }
    // Show the last loaded sets immediately; the poll below refreshes only when the
    // trophy files actually changed (repository fingerprint), so re-opening the tab
    // no longer re-parses every game from scratch.
    var trophySets by remember(gameId) {
        mutableStateOf(gameId.takeIf(String::isNotBlank)?.let { repository.cachedForTitle(context, it) })
    }
    var isLoading by remember(gameId) { mutableStateOf(trophySets == null) }

    LaunchedEffect(context, gameId) {
        while (true) {
            val loaded = if (gameId.isBlank()) {
                emptyList()
            } else {
                withContext(Dispatchers.IO) {
                    repository.loadForTitle(context, gameId)
                }
            }
            if (loaded != trophySets) {
                trophySets = loaded
            }
            isLoading = false
            delay(2_500)
        }
    }

    val sets = trophySets.orEmpty()

    if (isLoading) {
        MenuSection(
            title = stringResource(R.string.achievements_title),
            subtitle = stringResource(R.string.emulation_achievements_loading),
            badge = null
        ) {
            repeat(4) {
                AchievementMenuSkeleton()
            }
        }
        return
    }

    if (sets.isEmpty()) {
        MenuSection(
            title = stringResource(R.string.achievements_title),
            subtitle = stringResource(R.string.emulation_achievements_empty),
            badge = null
        ) {
            MenuEmptyAchievements()
        }
        return
    }

    sets.forEach { set ->
        MenuSection(
            title = set.setName.ifBlank { set.gameTitle.ifBlank { stringResource(R.string.achievements_title) } },
            subtitle = stringResource(R.string.achievements_progress_count, set.unlockedCount, set.trophyCount),
            badge = null
        ) {
            AchievementSetProgress(set = set)
            set.groups.forEach { group ->
                if (group.name.isNotBlank() && set.groups.size > 1) {
                    Text(
                        text = group.name,
                        style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.SemiBold),
                        color = emulationMenuPalette().textSecondary,
                        modifier = Modifier.padding(top = 4.dp)
                    )
                }
                group.trophies.forEach { trophy ->
                    AchievementMenuRow(trophy = trophy)
                }
            }
        }
    }
}

@Composable
private fun AchievementSetProgress(set: VitaTrophySet) {
    val palette = emulationMenuPalette()
    val progress = if (set.trophyCount > 0) set.unlockedCount / set.trophyCount.toFloat() else 0f
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .clip(neonShape(20.dp))
            .background(MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.34f))
            .menuFrame(RuntimeMenuSurfaceRole.Achievement, neonShape(20.dp))
            .padding(horizontal = 16.dp, vertical = 16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp)
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            Surface(
                modifier = Modifier.size(width = 28.dp, height = 42.dp),
                shape = androidx.compose.ui.graphics.RectangleShape,
                color = androidx.compose.ui.graphics.Color.Transparent,
                border = runtimeMenuBorder(RuntimeMenuSurfaceRole.Artwork, MaterialTheme.colorScheme),
            ) {
                GameCoverArt(
                    titleId = set.titleId,
                    fallbackIconPath = set.gameIconPath,
                    contentDescription = set.gameTitle,
                    fallbackTitle = set.gameTitle,
                    modifier = Modifier.fillMaxSize()
                )
            }
            Column(modifier = Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(
                    text = set.gameTitle,
                    style = MaterialTheme.typography.bodyMedium.copy(fontWeight = FontWeight.SemiBold),
                    color = palette.textPrimary,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                Text(
                    text = stringResource(R.string.achievements_progress_count, set.unlockedCount, set.trophyCount),
                    style = MaterialTheme.typography.labelMedium,
                    color = MaterialTheme.colorScheme.primary
                )
            }
        }
        LinearProgressIndicator(
            progress = { progress.coerceIn(0f, 1f) },
            modifier = Modifier.fillMaxWidth(),
            color = MaterialTheme.colorScheme.primary,
            trackColor = palette.subtle
        )
    }
}

@Composable
private fun AchievementMenuRow(trophy: VitaTrophy) {
    val palette = emulationMenuPalette()
    val hiddenLocked = trophy.hidden && !trophy.unlocked
    Row(
        modifier = Modifier
            .fillMaxWidth()
            // the menu scrolls with the focus: without it a gamepad cannot get to the end of the list
            .controllerFocus(shape = neonShape(16.dp))
            .focusable()
            .clip(neonShape(16.dp))
            .background(MaterialTheme.colorScheme.surface.copy(alpha = 0.80f))
            .menuFrame(RuntimeMenuSurfaceRole.Achievement, neonShape(16.dp))
            .padding(horizontal = 12.dp, vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(12.dp)
    ) {
        Surface(
            modifier = Modifier.size(42.dp),
            shape = neonShape(10.dp),
            color = palette.panelSoft,
            border = BorderStroke(1.dp, palette.subtle)
        ) {
            if (hiddenLocked) {
                Box(modifier = Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                    Icon(
                        imageVector = Icons.Rounded.Lock,
                        contentDescription = null,
                        tint = palette.textSecondary,
                        modifier = Modifier.size(20.dp)
                    )
                }
            } else {
                LocalImage(
                    path = trophy.iconPath,
                    contentDescription = trophy.name,
                    fallbackLabel = trophy.name.ifBlank { "?" },
                    modifier = Modifier.fillMaxSize()
                )
            }
        }
        Column(
            modifier = Modifier.weight(1f),
            verticalArrangement = Arrangement.spacedBy(2.dp)
        ) {
            Text(
                text = if (hiddenLocked) stringResource(R.string.achievements_hidden_trophy) else trophy.name.ifBlank { stringResource(R.string.achievements_trophy) },
                style = MaterialTheme.typography.bodyMedium.copy(fontWeight = FontWeight.SemiBold),
                color = if (trophy.unlocked) palette.textPrimary else palette.textSecondary,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis
            )
            Text(
                text = if (hiddenLocked) stringResource(R.string.achievements_hidden_trophy_body) else trophy.detail,
                style = MaterialTheme.typography.bodySmall,
                color = palette.textSecondary,
                maxLines = 2,
                overflow = TextOverflow.Ellipsis
            )
        }
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            if (trophy.unlocked) {
                AchievementUnlockedMark()
            }
            AchievementGradeBadge(grade = trophy.grade, unlocked = trophy.unlocked)
        }
    }
}

@Composable
private fun AchievementUnlockedMark() {
    val color = Color(0xFF34D27A)
    Surface(
        modifier = Modifier.size(22.dp),
        shape = CircleShape,
        color = color.copy(alpha = 0.14f),
        border = BorderStroke(1.dp, color.copy(alpha = 0.38f))
    ) {
        Box(
            modifier = Modifier.fillMaxSize(),
            contentAlignment = Alignment.Center
        ) {
            Icon(
                imageVector = Icons.Rounded.CheckCircle,
                contentDescription = null,
                tint = color,
                modifier = Modifier.size(15.dp)
            )
        }
    }
}

@Composable
private fun AchievementGradeBadge(
    grade: VitaTrophyGrade,
    unlocked: Boolean
) {
    val color = if (!unlocked) {
        emulationMenuPalette().textSecondary.copy(alpha = 0.72f)
    } else {
        when (grade) {
            VitaTrophyGrade.Platinum -> Color(0xFF7AD8FF)
            VitaTrophyGrade.Gold -> Color(0xFFE1AA28)
            VitaTrophyGrade.Silver -> Color(0xFFB9C1CB)
            VitaTrophyGrade.Bronze -> Color(0xFFB8794A)
            VitaTrophyGrade.Unknown -> MaterialTheme.colorScheme.primary
        }
    }
    Surface(
        modifier = Modifier.size(34.dp),
        shape = CircleShape,
        color = color.copy(alpha = if (unlocked) 0.18f else 0.08f),
        border = BorderStroke(1.dp, color.copy(alpha = 0.45f))
    ) {
        Box(modifier = Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
            Text(
                text = when (grade) {
                    VitaTrophyGrade.Platinum -> "P"
                    VitaTrophyGrade.Gold -> "G"
                    VitaTrophyGrade.Silver -> "S"
                    VitaTrophyGrade.Bronze -> "B"
                    VitaTrophyGrade.Unknown -> "-"
                },
                style = MaterialTheme.typography.labelMedium.copy(fontWeight = FontWeight.Bold),
                color = color
            )
        }
    }
}

@Composable
private fun AchievementMenuSkeleton() {
    val palette = emulationMenuPalette()
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clip(neonShape(18.dp))
            .background(MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.36f))
            .menuFrame(RuntimeMenuSurfaceRole.Achievement, neonShape(18.dp))
            .padding(horizontal = 16.dp, vertical = 14.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        Box(
            modifier = Modifier
                .size(42.dp)
                .clip(neonShape(10.dp))
                .background(palette.subtle)
        )
        Column(modifier = Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(7.dp)) {
            Box(
                modifier = Modifier
                    .fillMaxWidth(0.7f)
                    .height(12.dp)
                    .clip(neonPillShape())
                    .background(palette.subtle)
            )
            Box(
                modifier = Modifier
                    .fillMaxWidth(0.48f)
                    .height(10.dp)
                    .clip(neonPillShape())
                    .background(palette.subtle.copy(alpha = 0.72f))
            )
        }
    }
}

@Composable
private fun MenuEmptyAchievements() {
    val palette = emulationMenuPalette()
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clip(neonShape(18.dp))
            .background(MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.36f))
            .menuFrame(RuntimeMenuSurfaceRole.Achievement, neonShape(18.dp))
            .padding(horizontal = 16.dp, vertical = 14.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        Icon(
            imageVector = Icons.Rounded.EmojiEvents,
            contentDescription = null,
            tint = MaterialTheme.colorScheme.primary,
            modifier = Modifier.size(24.dp)
        )
        Text(
            text = stringResource(R.string.emulation_achievements_empty_body),
            style = MaterialTheme.typography.bodySmall,
            color = palette.textSecondary
        )
    }
}

@Composable
private fun MenuTopActions(paused: Boolean, callbacks: EmulationMenuCallbacks) {
    Row(
        modifier = Modifier.fillMaxWidth().tvFocusGroup(),
        horizontalArrangement = Arrangement.spacedBy(12.dp)
    ) {
        MenuTopAction(
            icon = if (paused) Icons.Rounded.PlayArrow else Icons.Rounded.Pause,
            text = stringResource(if (paused) R.string.emulation_resume else R.string.emulation_pause),
            onClick = callbacks.onPauseToggle,
            modifier = Modifier.weight(1f)
        )
        MenuTopAction(
            icon = Icons.AutoMirrored.Rounded.ExitToApp,
            text = stringResource(R.string.emulation_menu_exit_game),
            onClick = callbacks.onExit,
            destructive = true,
            modifier = Modifier.weight(1f)
        )
    }
}

@Composable
private fun MenuTopAction(
    icon: ImageVector,
    text: String,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    destructive: Boolean = false
) {
    val palette = emulationMenuPalette()
    val tint = if (destructive) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.primary
    Surface(
        modifier = modifier.controllerFocus(shape = neonShape(16.dp)),
        shape = neonShape(16.dp),
        color = if (destructive) MaterialTheme.colorScheme.error.copy(alpha = 0.15f) else MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.55f),
        border = runtimeMenuBorder(RuntimeMenuSurfaceRole.Action, MaterialTheme.colorScheme),
        onClick = onClick
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 16.dp, vertical = 16.dp),
            horizontalArrangement = Arrangement.Center,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Icon(imageVector = icon, contentDescription = null, tint = tint, modifier = Modifier.size(20.dp))
            Text(
                text = text,
                autoSize = WholeWords(MaterialTheme.typography.bodyMedium.fontSize),
                style = MaterialTheme.typography.bodyMedium.copy(fontWeight = FontWeight.ExtraBold),
                color = if (destructive) MaterialTheme.colorScheme.error else palette.textPrimary,
                modifier = Modifier.padding(start = 12.dp)
            )
        }
    }
}

@Composable
private fun MenuTabs(
    selectedTab: EmulationMenuTab,
    onSelected: (EmulationMenuTab) -> Unit,
    iconOnly: Boolean,
    onClose: () -> Unit
) {
    val tabs = emulationMenuTabs()
    val tv = LocalTvUiEnvironment.current.enabled
    val listState = rememberLazyListState()
    LaunchedEffect(selectedTab) {
        val index = tabs.indexOfFirst { it.tab == selectedTab }.coerceAtLeast(0)
        withFrameNanos { }
        val layout = listState.layoutInfo
        val item = layout.visibleItemsInfo.firstOrNull { it.index == index }
        if (item == null) listState.animateScrollToItem(index) else {
            val delta = centeredTabScrollDelta(item.offset, item.size,
                layout.viewportStartOffset, layout.viewportEndOffset)
            if (kotlin.math.abs(delta) > 1f) listState.animateScrollBy(delta)
        }
    }
    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        FadingLazyRow(state = listState, modifier = Modifier.weight(1f).tvFocusGroup(),
            contentPadding = PaddingValues(start = 12.dp, end = if (iconOnly) 8.dp else 12.dp,
                top = 10.dp, bottom = 10.dp),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            verticalAlignment = Alignment.CenterVertically) {
            items(tabs, key = { it.tab }) { item ->
                MenuNavigationItem(item.icon, item.label, selectedTab == item.tab,
                    modifier = Modifier.tvChosen(selectedTab == item.tab),
                    iconOnly = iconOnly && !(tv && selectedTab == item.tab), rail = false, onClick = { onSelected(item.tab) })
            }
            if (!iconOnly) item(key = "close") {
                MenuNavigationItem(Icons.AutoMirrored.Rounded.ExitToApp, stringResource(R.string.common_close),
                    selected = false, destructive = true, iconOnly = false, rail = false, onClick = onClose)
            }
        }
        if (iconOnly) MenuNavigationItem(Icons.AutoMirrored.Rounded.ExitToApp,
            stringResource(R.string.common_close), selected = false, destructive = true,
            iconOnly = true, rail = false, modifier = Modifier.padding(end = 12.dp), onClick = onClose)
    }
}

@Composable
private fun MenuVerticalTabs(
    selectedTab: EmulationMenuTab,
    onSelected: (EmulationMenuTab) -> Unit,
    iconOnly: Boolean,
    modifier: Modifier = Modifier,
    inPanel: Boolean = !iconOnly,
    onClose: () -> Unit
) {
    val tv = LocalTvUiEnvironment.current.enabled
    val scheme = MaterialTheme.colorScheme
    val requester = remember { BringIntoViewRequester() }
    LaunchedEffect(selectedTab) {
        withFrameNanos { }
        requester.bringIntoView()
    }
    Surface(modifier = modifier,
        shape = if (!inPanel) neonShape(24.dp) else neonShapeCorners(topStart = 24.dp, bottomStart = 24.dp),
        color = if (!inPanel) scheme.surface else scheme.surfaceContainerLow,
        border = BorderStroke(1.dp, scheme.outlineVariant.copy(alpha = 0.48f))) {
        // Without the room for a finger around them all the tabs are in view at once on a TV.
        val touchSize = if (tv) 0.dp else LocalMinimumInteractiveComponentSize.current
        CompositionLocalProvider(LocalMinimumInteractiveComponentSize provides touchSize) { Box(Modifier.fillMaxSize()) {
            Column(modifier = Modifier.fillMaxSize().verticalScroll(rememberScrollState()).tvFocusGroup(side = true)
                .padding(vertical = if (tv) 12.dp else 16.dp, horizontal = if (iconOnly) 10.dp else 12.dp),
                verticalArrangement = Arrangement.spacedBy(if (tv) 5.dp else 10.dp),
                horizontalAlignment = Alignment.CenterHorizontally) {
                emulationMenuTabs().forEach { item ->
                    val selected = selectedTab == item.tab
                    MenuNavigationItem(item.icon, item.label, selected, iconOnly = iconOnly, rail = iconOnly,
                        modifier = Modifier.tvChosen(selected).then(if (selected) Modifier.bringIntoViewRequester(requester) else Modifier)
                            .then(if (!iconOnly) Modifier.fillMaxWidth() else Modifier),
                        onClick = { onSelected(item.tab) })
                }
                Spacer(Modifier.weight(1f))
                MenuNavigationItem(Icons.AutoMirrored.Rounded.ExitToApp, stringResource(R.string.common_close),
                    selected = false, destructive = true, iconOnly = iconOnly, rail = iconOnly,
                    modifier = if (!iconOnly) Modifier.fillMaxWidth() else Modifier, onClick = onClose)
            }
            if (LocalNeonTheme.current) NeonCrtOverlay()
        } }
    }
}

@Composable
private fun MenuNavigationItem(
    icon: ImageVector,
    label: String,
    selected: Boolean,
    iconOnly: Boolean,
    rail: Boolean,
    modifier: Modifier = Modifier,
    destructive: Boolean = false,
    onClick: () -> Unit
) {
    val scheme = MaterialTheme.colorScheme
    val shape = neonShape(if (rail) 18.dp else if (iconOnly) 14.dp else 16.dp)
    var focused by remember { mutableStateOf(false) }
    val role = if (rail) RuntimeMenuSurfaceRole.RailNavigation else RuntimeMenuSurfaceRole.Navigation
    val iconScale by androidx.compose.animation.core.animateFloatAsState(
        targetValue = if (rail && selected && !destructive) 1.08f else 1f,
        animationSpec = androidx.compose.animation.core.tween(220), label = "menuRailIconScale")
    val tint = when {
        destructive -> scheme.error
        selected -> scheme.onPrimaryContainer
        else -> scheme.onSurfaceVariant
    }
    Surface(onClick = onClick, modifier = modifier.controllerFocus(shape).onFocusChanged { focused = it.isFocused },
        shape = shape, color = when {
            destructive -> scheme.error.copy(alpha = 0.12f)
            selected -> scheme.primaryContainer
            else -> scheme.surfaceVariant.copy(alpha = if (rail) 0.32f else 0.26f)
        }, border = runtimeMenuBorder(role, scheme, selected = selected, destructive = destructive,
            // On a TV the surface shows the focus itself.
            focused = focused && !LocalTvUiEnvironment.current.enabled)) {
        if (rail) Box(Modifier.size(52.dp), contentAlignment = Alignment.Center) {
            Icon(icon, label, tint = tint, modifier = Modifier.size(22.dp).graphicsLayer { scaleX = iconScale; scaleY = iconScale })
        } else Row(modifier = Modifier.padding(horizontal = if (iconOnly) 13.dp else 14.dp,
            // All the tabs fit the height of a TV, in the languages with tall letters too.
            vertical = if (iconOnly) 12.dp else if (LocalTvUiEnvironment.current.enabled) 9.dp else 13.dp),
            verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            Icon(icon, label, tint = tint, modifier = Modifier.size(21.dp))
            if (!iconOnly) Text(label, style = MaterialTheme.typography.labelLarge,
                color = if (destructive) scheme.error else if (selected) scheme.onPrimaryContainer else scheme.onSurface,
                maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
    }
}

private data class EmulationMenuTabItem(
    val tab: EmulationMenuTab,
    val label: String,
    val icon: ImageVector
)

@Composable
private fun emulationMenuTabs(): List<EmulationMenuTabItem> = listOf(
    EmulationMenuTabItem(EmulationMenuTab.Game, stringResource(R.string.emulation_tab_game), Icons.Rounded.Menu),
    EmulationMenuTabItem(EmulationMenuTab.SaveStates, stringResource(R.string.emulation_tab_savestates), Icons.Rounded.Save),
    EmulationMenuTabItem(EmulationMenuTab.Controls, stringResource(R.string.emulation_tab_controls), Icons.Rounded.TouchApp),
    EmulationMenuTabItem(EmulationMenuTab.Display, stringResource(R.string.emulation_tab_display), Icons.Rounded.Fullscreen),
    EmulationMenuTabItem(EmulationMenuTab.Shaders, stringResource(R.string.shader_scope_ingame), Icons.Rounded.Gradient),
    EmulationMenuTabItem(EmulationMenuTab.Cheats, stringResource(R.string.emulation_tab_cheats), Icons.Rounded.AutoFixHigh),
    EmulationMenuTabItem(EmulationMenuTab.System, stringResource(R.string.emulation_tab_system), Icons.Rounded.SettingsSuggest),
    EmulationMenuTabItem(
        EmulationMenuTab.Achievements,
        stringResource(R.string.emulation_tab_achievements),
        Icons.Rounded.EmojiEvents
    ),
    EmulationMenuTabItem(
        EmulationMenuTab.Gamepad,
        stringResource(R.string.emulation_tab_gamepad),
        Icons.Rounded.SportsEsports
    )
).filter { it.tab != EmulationMenuTab.Cheats || CHEATS_ENABLED }

/** Callbacks bag вЂ” keeps `EmulationGameMenu` signature compact and testable. */
data class EmulationMenuCallbacks(
    val onPauseToggle: () -> Unit,
    val onExit: () -> Unit,
    val onEditControls: () -> Unit,
    val onControlsVisibility: () -> Unit,
    val onOpenKeyboardMouseSettings: () -> Unit,
    val onOpenGamepadMapping: () -> Unit,
    val onResetOverlay: () -> Unit,
    val onTouchSwitch: (Boolean) -> Unit,
    val onOverlayScale: (Float) -> Unit,
    val onOverlayOpacity: (Int) -> Unit,
    val onAudioVolume: (Int) -> Unit,
    val onResolutionMultiplier: (Float) -> Unit = {},
    val onScreenFilter: (String) -> Unit = {},
    /** The game's own frame generation mode (null: as in the general settings), switched live. */
    val touchThroughOverride: Boolean? = null,
    val onTouchThrough: (Boolean?) -> Unit = {},
    val frameGenerationOverride: String? = null,
    val onFrameGeneration: (String?) -> Unit = {},
    /** Largest resolution multiplier the running session can switch to; 0 hides the resolution row. */
    val screenFilterMask: Int = LiveGraphicsSettings.BASIC_FILTER_MASK,
    val liveResolutionLimit: Float = 0f,
    val resolutionApplying: Boolean = false,
    /** Resolution the session renders right now (0 = unknown); the chip shows this, not the stored profile value. */
    val liveResolution: Float = 0f,
    val onStretchDisplay: (Boolean) -> Unit,
    val onFrameLimit: (Int) -> Unit,
    /** The running game's frame-rate mode (game default / 30 / 60), switched live. */
    val frameRate: GameFrameRateMenuState = GameFrameRateMenuState(),
    val onFrameRateMode: (GameFrameRateMode) -> Unit = {},
    val onShowShaderNotice: (Boolean) -> Unit,
    val onPstvMode: (Boolean) -> Unit,
    val onGamepadDeadzone: (Float) -> Unit,
    val onGamepadAnalogMultiplier: (Float) -> Unit,
    val onGamepadTriggerThreshold: (Float) -> Unit,
    val onGamepadButtonProfile: (String) -> Unit,
    val onGamepadVibration: (Boolean) -> Unit,
    val onGamepadVibrationStrength: (Int) -> Unit,
    val onDeviceVibrationFallback: (Boolean) -> Unit,
    val onGamepadSwapSticks: (Boolean) -> Unit,
    val onGamepadInvertLeftY: (Boolean) -> Unit,
    val onGamepadInvertRightY: (Boolean) -> Unit,
    val onCheatsMaster: (Boolean) -> Unit,
    val onCheatToggle: (String, Int, Boolean) -> Unit,
    val onCheatsGroupToggle: (String, List<Int>, Boolean) -> Unit,
    val onCheatsImport: () -> Unit,
    val onCheatsReload: suspend () -> Unit = {},
    val onSaveStateSlotSelected: (Int) -> Unit,
    val onSaveStateSave: (Int) -> Unit,
    val onSaveStateLoad: (Int) -> Unit,
    val onSaveStateDelete: (Int) -> Unit,
    val onQuickSaveState: () -> Unit,
    val onQuickLoadState: () -> Unit,
    val onRearTouchSettings: () -> Unit = {},
    val onEdgeHandleChange: (Boolean) -> Unit = {},
    val onOpenGuide: () -> Unit = {},
    val onCloseMenu: () -> Unit = {}
)

/** Slot list state rendered by the save-state tab and the quick bar. */
data class SaveStateMenuState(
    val slots: List<SaveStateSlot> = emptyList(),
    val selectedSlot: Int = SaveStateRepository.QUICK_SLOT,
    val busy: Boolean = false,
    val busySaving: Boolean = false,
    val busyLoading: Boolean = false,
    val canInteract: Boolean = true
)

private enum class MenuBadge { Broken }

@Composable
private fun SheetHandle() {
    val palette = emulationMenuPalette()
    Box(
        modifier = Modifier
            .fillMaxWidth()
            .height(20.dp),
        contentAlignment = Alignment.Center
    ) {
        Box(
            modifier = Modifier
                .size(width = 42.dp, height = 4.dp)
                .clip(neonShape(2.dp))
                .background(palette.textSecondary.copy(alpha = 0.26f))
        )
    }
}

@Composable
private fun MenuHeader(
    gameTitle: String,
    gameId: String,
    gameIconPath: String?,
    sessionElapsedMs: Long
) {
    val palette = emulationMenuPalette()
    val displayTitle = gameTitle.ifBlank {
        gameId.ifBlank { stringResource(R.string.emulation_menu_unknown_game) }
    }
    val tv = LocalTvUiEnvironment.current.enabled
    val sessionPill: @Composable () -> Unit = {
        Surface(
            shape = neonPillShape(),
            color = MaterialTheme.colorScheme.primaryContainer.copy(alpha = 0.42f),
            border = BorderStroke(1.dp, MaterialTheme.colorScheme.primary.copy(alpha = 0.18f))
        ) {
            Text(
                text = stringResource(
                    R.string.play_time_current_session,
                    formatPlayDuration(sessionElapsedMs)
                ),
                style = MaterialTheme.typography.labelSmall.copy(fontWeight = FontWeight.SemiBold),
                color = MaterialTheme.colorScheme.primary,
                modifier = Modifier.padding(horizontal = 10.dp, vertical = 4.dp)
            )
        }
    }
    Surface(
        shape = neonShape(22.dp),
        color = palette.row,
        border = runtimeMenuBorder(RuntimeMenuSurfaceRole.Header, MaterialTheme.colorScheme)
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .background(
                    Brush.horizontalGradient(
                        listOf(
                            MaterialTheme.colorScheme.primary.copy(alpha = 0.14f),
                            MaterialTheme.colorScheme.primary.copy(alpha = 0.05f)
                        )
                    )
                )
                .padding(horizontal = 18.dp, vertical = 16.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp)
        ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(16.dp)
        ) {
            Surface(
                modifier = Modifier.size(width = 74.dp, height = 111.dp),
                shape = androidx.compose.ui.graphics.RectangleShape,
                color = androidx.compose.ui.graphics.Color.Transparent,
                border = runtimeMenuBorder(RuntimeMenuSurfaceRole.Artwork, MaterialTheme.colorScheme),
            ) {
                GameCoverArt(
                    titleId = gameId,
                    fallbackIconPath = gameIconPath,
                    contentDescription = displayTitle,
                    fallbackTitle = displayTitle,
                    modifier = Modifier.fillMaxSize()
                )
            }
            Column(
                modifier = Modifier.weight(1f),
                verticalArrangement = Arrangement.spacedBy(4.dp)
            ) {
                Text(
                    text = displayTitle,
                    style = MaterialTheme.typography.headlineSmall.copy(fontWeight = FontWeight.Bold),
                    color = palette.textPrimary,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis
                )
                Text(
                    text = gameId.ifBlank { stringResource(R.string.emulation_menu_title) },
                    style = MaterialTheme.typography.bodySmall,
                    color = palette.textSecondary,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis
                )
                if (tv) {
                    Row(
                        modifier = Modifier.fillMaxWidth().tvFocusGroup(),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(8.dp)
                    ) {
                        Spacer(modifier = Modifier.weight(1f))
                        sessionPill()
                    }
                }
            }
        }
        // The device under the game, the time played at the lower right.
        if (!tv) {
            DeviceHealthBadges {
                sessionPill()
            }
        }
        }
    }
}

@Composable
private fun MenuSection(
    title: String,
    subtitle: String,
    badge: MenuBadge? = null,
    content: @Composable () -> Unit
) {
    val palette = emulationMenuPalette()
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .menuFrame(RuntimeMenuSurfaceRole.Section, neonShape(16.dp))
            .padding(top = 8.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp)
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            Text(
                text = title,
                style = MaterialTheme.typography.labelSmall.copy(fontWeight = FontWeight.ExtraBold, letterSpacing = 1.sp),
                color = MaterialTheme.colorScheme.primary,
                modifier = Modifier.weight(1f).padding(horizontal = 4.dp)
            )
            when (badge) {
                MenuBadge.Broken -> Badge(
                    text = stringResource(R.string.emulation_cheats_broken),
                    color = BrokenBadgeColor
                )
                null -> Unit
            }
        }
        if (subtitle.isNotBlank()) {
            Text(
                text = subtitle,
                style = MaterialTheme.typography.bodySmall,
                color = palette.textSecondary
            )
            Spacer(modifier = Modifier.height(1.dp))
        }
        content()
    }
}

@Composable
private fun Badge(text: String, color: Color) {
    Surface(
        shape = neonPillShape(),
        color = color.copy(alpha = 0.18f),
        border = BorderStroke(1.dp, color.copy(alpha = 0.45f))
    ) {
        Text(
            text = text,
            style = MaterialTheme.typography.labelSmall.copy(fontWeight = FontWeight.Medium),
            color = color,
            modifier = Modifier.padding(horizontal = 8.dp, vertical = 2.dp)
        )
    }
}

@Composable
private fun MenuToggleRow(
    label: String,
    /** What the info dot tells about the option. Always given, so no option is left without: null only for a cheat or a group of them. */
    help: String?,
    checked: Boolean,
    enabled: Boolean = true,
    badge: MenuBadge? = null,
    subtitle: String? = null,
    onCheckedChange: (Boolean) -> Unit
) {
    val palette = emulationMenuPalette()
    val aside = remember { HelpAside() }
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .helpAside(aside, help != null)
            .controllerFocus(shape = neonShape(16.dp), enabled = enabled)
            .clip(neonShape(16.dp))
            .clickable(enabled = enabled) { onCheckedChange(!checked) }
            .background(MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.35f))
            .menuFrame(RuntimeMenuSurfaceRole.Settings, neonShape(16.dp))
            .padding(horizontal = 16.dp, vertical = 12.dp),
        horizontalArrangement = Arrangement.spacedBy(12.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        Column(
            modifier = Modifier.weight(1f),
            verticalArrangement = Arrangement.spacedBy(4.dp)
        ) {
            TitleWithHelp(
                text = label,
                helpText = help,
                focusRequester = aside.button,
                returnFocusRequester = aside.row,
                resetTip = false,
                style = MaterialTheme.typography.bodyMedium.copy(fontWeight = FontWeight.Medium),
                color = palette.textPrimary.copy(alpha = if (enabled) 1f else 0.48f)
            )
            if (subtitle != null) Text(text = subtitle, style = MaterialTheme.typography.bodySmall,
                color = palette.textSecondary.copy(alpha = if (enabled) 1f else 0.48f))
            RowBadge(badge)
        }
        Switch(
            checked = checked,
            enabled = enabled,
            onCheckedChange = null,
            modifier = Modifier.scale(0.85f),
            colors = androidx.compose.material3.SwitchDefaults.colors(
                checkedThumbColor = MaterialTheme.colorScheme.primary,
                checkedTrackColor = MaterialTheme.colorScheme.primary.copy(alpha = 0.4f)
            )
        )
    }
}

@Composable
private fun MenuSliderRow(
    label: String,
    help: String?,
    value: Float,
    /** the text of a slider position, also while the thumb is dragged */
    valueText: @Composable (Float) -> String,
    valueRange: ClosedFloatingPointRange<Float>,
    steps: Int,
    enabled: Boolean = true,
    badge: MenuBadge? = null,
    onValueChange: (Float) -> Unit
) {
    val palette = emulationMenuPalette()
    var pendingValue by remember(label) { mutableFloatStateOf(value) }
    LaunchedEffect(value) {
        pendingValue = value
    }
    val sliderFocus = remember { SliderFocus() }
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .sliderGroup(sliderFocus)
            .menuFrame(RuntimeMenuSurfaceRole.Slider, neonShape(12.dp)),
        verticalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.Top,
            horizontalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            Column(
                modifier = Modifier.weight(1f),
                verticalArrangement = Arrangement.spacedBy(4.dp)
            ) {
                TitleWithHelp(
                    text = label,
                    helpText = help,
                    resetTip = false,
                    modifier = Modifier.sliderHelp(sliderFocus, enabled),
                    style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.Bold),
                    color = palette.textSecondary.copy(alpha = if (enabled) 1f else 0.48f)
                )
                RowBadge(badge)
            }
            Text(
                text = valueText(pendingValue),
                style = MaterialTheme.typography.bodySmall.copy(fontWeight = FontWeight.Medium),
                color = if (enabled) MaterialTheme.colorScheme.primary else palette.textSecondary.copy(alpha = 0.48f),
                modifier = Modifier.widthIn(max = 140.dp),
                maxLines = 2
            )
        }
        SyncedSlider(
            value = pendingValue,
            onValueChange = { pendingValue = it },
            onValueChangeFinished = { onValueChange(pendingValue) },
            enabled = enabled,
            valueRange = valueRange,
            steps = steps
        )
    }
}

@Composable
private fun RowBadge(badge: MenuBadge?) {
    if (badge != null) {
        Box(modifier = Modifier.padding(end = 8.dp)) {
            when (badge) {
                MenuBadge.Broken -> Badge(
                    text = stringResource(R.string.emulation_cheats_broken),
                    color = BrokenBadgeColor
                )
            }
        }
    }
}

@Composable
private fun MenuFrameRateRow(state: GameFrameRateMenuState, onSelected: (GameFrameRateMode) -> Unit) {
    val palette = emulationMenuPalette()
    Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
        TitleWithHelp(
            text = stringResource(R.string.game_frame_rate),
            helpText = stringResource(R.string.game_frame_rate_help),
            resetTip = false,
            style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.Bold),
            color = palette.textSecondary
        )
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .tvFocusGroup()
                .horizontalBleed(LocalMenuScrollInset.current)
                .fadingHorizontalScroll(rememberScrollState())
                .padding(horizontal = LocalMenuScrollInset.current),
            horizontalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            GameFrameRateChips(selected = state.mode, patched = state.patched, enabled = !state.busy, onSelected = onSelected)
        }
        val outcome = GameFrameRateUi.visibleOutcome(state.mode, state.outcome)
        when {
            state.busy -> Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                CircularProgressIndicator(modifier = Modifier.size(16.dp), strokeWidth = 2.dp)
                Text(
                    stringResource(if (state.downloading) R.string.game_frame_rate_downloading else R.string.game_frame_rate_applying),
                    style = MaterialTheme.typography.bodySmall,
                    color = palette.textSecondary
                )
            }
            else -> {
                if (state.downloadFailed) {
                    Text(
                        stringResource(R.string.game_frame_rate_download_failed),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.error
                    )
                }
                if (outcome != null) {
                    Text(
                        stringResource(GameFrameRateUi.outcomeText(outcome)),
                        style = MaterialTheme.typography.bodySmall,
                        color = palette.textSecondary
                    )
                }
            }
        }
    }
}

@Composable
private fun MenuChipRow(
    label: String,
    help: String?,
    selected: Int,
    options: List<Pair<Int, String>>,
    enabled: Boolean = true,
    onSelected: (Int) -> Unit
) {
    val palette = emulationMenuPalette()
    NameAndChoices(10.dp) {
        TitleWithHelp(
            text = label,
            helpText = help,
            resetTip = false,
            style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.Bold),
            color = palette.textSecondary.copy(alpha = if (enabled) 1f else 0.48f)
        )
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .tvFocusGroup()
                .horizontalBleed(LocalMenuScrollInset.current)
                .fadingHorizontalScroll(rememberScrollState())
                .padding(horizontal = LocalMenuScrollInset.current),
            horizontalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            options.forEach { (value, text) ->
                FilterChip(
                    modifier = Modifier.tvChosen(selected == value),
                    colors = com.sbro.emucorev.ui.common.premiumFilterChipColors(),
                    shape = neonChipShape(),
                    selected = selected == value,
                    onClick = { onSelected(value) },
                    enabled = enabled,
                    label = { Text(text) }
                )
            }
        }
    }
}

@Composable
private fun MenuActionRow(
    icon: ImageVector,
    title: String,
    subtitle: String,
    onClick: () -> Unit,
    destructive: Boolean = false,
    enabled: Boolean = true
) {
    val palette = emulationMenuPalette()
    val containerColor = if (destructive) {
        MaterialTheme.colorScheme.error.copy(alpha = 0.15f)
    } else {
        MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.55f)
    }
    val tint = when {
        !enabled -> palette.textSecondary.copy(alpha = 0.5f)
        destructive -> MaterialTheme.colorScheme.error
        else -> palette.textPrimary
    }
    Surface(
        modifier = Modifier
            .fillMaxWidth()
            .controllerFocus(shape = neonShape(16.dp), enabled = enabled)
            .clip(neonShape(16.dp))
            .clickable(enabled = enabled, onClick = onClick),
        shape = neonShape(16.dp),
        color = containerColor,
        border = runtimeMenuBorder(RuntimeMenuSurfaceRole.Action, MaterialTheme.colorScheme)
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 16.dp, vertical = 16.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            Icon(imageVector = icon, contentDescription = null, tint = tint, modifier = Modifier.size(20.dp))
            Column(modifier = Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(
                    text = title,
                    style = MaterialTheme.typography.bodyMedium.copy(fontWeight = FontWeight.ExtraBold),
                    color = tint
                )
                Text(
                    text = subtitle,
                    style = MaterialTheme.typography.bodySmall,
                    color = palette.textSecondary.copy(alpha = if (enabled) 1f else 0.48f)
                )
            }
        }
    }
}
