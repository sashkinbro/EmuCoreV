// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.settings

import kotlin.math.roundToInt
import androidx.compose.material.icons.rounded.Speed
import com.sbro.emucorev.core.MotionKind
import com.sbro.emucorev.core.AnimationSpeeds
import com.sbro.emucorev.ui.common.sliderHelp
import com.sbro.emucorev.ui.common.sliderGroup
import com.sbro.emucorev.ui.common.SliderFocus
import com.sbro.emucorev.data.store.StoreKind
import com.sbro.emucorev.data.store.StoreFontPacks
import com.sbro.emucorev.ui.common.fadingHorizontalScroll
import com.sbro.emucorev.ui.common.safeLaunch
import com.sbro.emucorev.ui.common.showNoDocumentPickerMessage
import androidx.compose.runtime.setValue
import androidx.compose.runtime.getValue
import androidx.compose.foundation.interaction.MutableInteractionSource
import com.sbro.emucorev.ui.common.gamepadFocusableCard
import com.sbro.emucorev.ui.theme.neon.neonChipShape
import android.net.Uri
import android.widget.Toast
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import com.sbro.emucorev.ui.theme.neon.neonShape

import com.sbro.emucorev.ui.theme.neon.neonPillShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Folder
import androidx.compose.material.icons.rounded.DeleteOutline
import androidx.compose.material.icons.rounded.CheckCircle
import androidx.compose.material.icons.rounded.Image
import androidx.compose.material.icons.rounded.Restore
import com.sbro.emucorev.ui.common.AppAlertDialog as AlertDialog
import com.sbro.emucorev.ui.theme.style.FilterChip
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import com.sbro.emucorev.ui.common.SyncedSlider
import com.sbro.emucorev.ui.theme.style.LinearProgressIndicator
import com.sbro.emucorev.ui.theme.style.Surface
import androidx.compose.material3.Text
import com.sbro.emucorev.ui.theme.style.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalWindowInfo
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.R
import com.sbro.emucorev.core.staysWhenScaled
import com.sbro.emucorev.data.AppFont
import com.sbro.emucorev.data.AppPreferences
import com.sbro.emucorev.data.CoverArtRepository
import com.sbro.emucorev.data.VitaCoverStyle
import com.sbro.emucorev.data.CustomizationSettings
import com.sbro.emucorev.data.TouchControlVisualStyle
import com.sbro.emucorev.ui.common.SectionCard
import com.sbro.emucorev.ui.common.GameCoverAspectRatio
import com.sbro.emucorev.ui.common.horizontalBleed
import com.sbro.emucorev.ui.common.rememberDebouncedClick
import com.sbro.emucorev.ui.theme.ThemeMode
import com.sbro.emucorev.ui.store.StoreEntryButton
import com.sbro.emucorev.data.theme.ThemePackageRepository
import androidx.compose.ui.platform.LocalConfiguration
import com.sbro.emucorev.ui.theme.neon.LocalNeonTheme
import com.sbro.emucorev.ui.theme.neon.NeonBlack
import com.sbro.emucorev.ui.theme.neon.NeonBlue
import com.sbro.emucorev.ui.theme.neon.neonAccentColor
import com.sbro.emucorev.ui.theme.neon.neonCornerAccent
import com.sbro.emucorev.ui.library.LibraryGridSizing
import java.io.File

@Composable
internal fun customizationBlocks(
    settings: CustomizationSettings,
    viewModel: SettingsViewModel,
    libraryContentWidthDp: Float,
    onOpenProTab: () -> Unit
): List<SettingsBlock> {
    val context = LocalContext.current
    val preferences = remember(context) { AppPreferences(context) }
    val coverArt = remember(context) { CoverArtRepository.get(context) }
    val coverStyle by coverArt.style.collectAsState()
    val clearingCoverCache by viewModel.coverCacheClearInProgress.collectAsState()
    val themeMode by preferences.themeModeFlow.collectAsState(initial = preferences.themeMode)
    val themePackageRepository = remember(context) { ThemePackageRepository.getInstance(context) }
    val installedThemePackages by themePackageRepository.installed.collectAsState()
    val appliedThemePackageId by preferences.themePackageIdFlow.collectAsState(initial = preferences.themePackageId)
    val themeLocaleTag = LocalConfiguration.current.locales[0]?.language ?: "en"
    val backgroundImported = stringResource(R.string.customization_background_imported)
    val backgroundFailed = stringResource(R.string.customization_background_failed)
    val fontImported = stringResource(R.string.customization_font_imported)
    val fontFailed = stringResource(R.string.customization_font_failed)
    var showResetDialog by rememberSaveable { mutableStateOf(false) }
    var showClearCoverCacheDialog by rememberSaveable { mutableStateOf(false) }
    val coverCacheClearedMessage = stringResource(R.string.settings_clear_cover_cache_success)
    val coverCachePartiallyClearedMessage = stringResource(R.string.settings_clear_cover_cache_partial)

    val backgroundPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        uri ?: return@rememberLauncherForActivityResult
        viewModel.importCustomizationBackground(uri) { result ->
            Toast.makeText(
                context,
                if (result.isSuccess) backgroundImported else backgroundFailed,
                Toast.LENGTH_SHORT
            ).show()
        }
    }
    val fontPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        uri ?: return@rememberLauncherForActivityResult
        viewModel.importCustomFont(uri) { result ->
            Toast.makeText(
                context,
                if (result.isSuccess) fontImported else fontFailed,
                Toast.LENGTH_SHORT
            ).show()
        }
    }

    if (showClearCoverCacheDialog) {
        AlertDialog(
            onDismissRequest = { showClearCoverCacheDialog = false },
            icon = {
                Icon(
                    imageVector = Icons.Rounded.DeleteOutline,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.primary
                )
            },
            title = { Text(stringResource(R.string.settings_clear_cover_cache_confirm_title)) },
            text = { Text(stringResource(R.string.settings_clear_cover_cache_confirm_body)) },
            confirmButton = {
                TextButton(
                    enabled = !clearingCoverCache,
                    onClick = {
                        showClearCoverCacheDialog = false
                        viewModel.clearCoverCache { result ->
                            Toast.makeText(
                                context,
                                if (result.fullyCleared) coverCacheClearedMessage else coverCachePartiallyClearedMessage,
                                Toast.LENGTH_SHORT
                            ).show()
                        }
                    }
                ) {
                    Text(stringResource(R.string.settings_clear_cover_cache_action))
                }
            },
            dismissButton = {
                TextButton(onClick = { showClearCoverCacheDialog = false }) {
                    Text(stringResource(android.R.string.cancel))
                }
            }
        )
    }

    if (showResetDialog) {
        com.sbro.emucorev.ui.common.DestructiveConfirmDialog(
            title = stringResource(R.string.customization_reset_confirm_title),
            message = stringResource(R.string.customization_reset_confirm_body),
            confirmLabel = stringResource(R.string.customization_reset_action),
            onConfirm = {
                viewModel.resetCustomization()
                coverArt.setStyle(VitaCoverStyle.THREE_D)
                showResetDialog = false
            },
            onDismissRequest = { showResetDialog = false }
        )
    }

    val touch = touchSettingsShown()
    val libraryLayout = stringResource(R.string.customization_library_layout)
    val theme = stringResource(R.string.settings_theme)
    val homeBackground = stringResource(R.string.customization_home_background)
    val homeBackgroundHelp = stringResource(R.string.settings_customization_background_help)
    val edgeHandle = stringResource(R.string.game_menu_edge_handle)
    val textAndFonts = stringResource(R.string.customization_text_and_fonts)
    val resetTitle = stringResource(R.string.customization_reset_section)
    val animationsTitle = stringResource(R.string.settings_animations_section)
    val speeds by viewModel.animationSpeeds.collectAsState()
    val liveBackground = com.sbro.emucorev.ui.theme.LocalThemeExtras.current.liveBackground != null
    return settingsBlocks {
        block("pro-promo") {
            com.sbro.emucorev.ui.common.ProPromoCard(
                variant = com.sbro.emucorev.ui.common.ProPromoVariant.THEMES,
                modifier = Modifier.padding(horizontal = com.sbro.emucorev.ui.theme.ScreenHorizontalPadding),
                onLearnMore = onOpenProTab
            )
        }
        block("preview") { CustomizationPreview(settings, libraryContentWidthDp) }
        section("library", libraryLayout, padding = 14.dp, name = R.string.customization_library_layout) {
            row(
                "cover-style",
                searchAs(R.string.settings_cover_art_style, R.string.settings_help_cover_art_style, R.string.settings_cover_art_style_3d, R.string.settings_cover_art_style_flat)
            ) {
                SettingChoiceRow(
                    title = stringResource(R.string.settings_cover_art_style),
                    description = stringResource(R.string.settings_help_cover_art_style),
                    onResetDefault = { coverArt.setStyle(VitaCoverStyle.THREE_D) }
                ) {
                    VitaCoverStyle.entries.forEach { style ->
                        FilterChip(
                            selected = coverStyle == style,
                            onClick = { coverArt.setStyle(style) },
                            shape = com.sbro.emucorev.ui.theme.neon.neonChipShape(),
                            colors = com.sbro.emucorev.ui.common.premiumFilterChipColors(),
                            label = {
                                Text(stringResource(if (style == VitaCoverStyle.THREE_D)
                                    R.string.settings_cover_art_style_3d else R.string.settings_cover_art_style_flat))
                            }
                        )
                    }
                }
            }
            row("recent-games", searchAs(R.string.settings_show_recent_games, R.string.settings_show_recent_games_desc)) {
                val showRecentGames by preferences.showRecentGamesFlow.collectAsState(initial = preferences.showRecentGames)
                SettingToggleRow(
                    title = stringResource(R.string.settings_show_recent_games),
                    description = stringResource(R.string.settings_show_recent_games_desc),
                    checked = showRecentGames,
                    onCheckedChange = { preferences.showRecentGames = it },
                    onResetDefault = { preferences.showRecentGames = true }
                )
            }
            row("cover-size", searchAs(R.string.customization_cover_size, R.string.settings_help_cover_size)) {
                CustomizationSlider(
                    title = stringResource(R.string.customization_cover_size),
                    help = stringResource(R.string.settings_help_cover_size),
                    valueLabel = stringResource(
                        R.string.customization_percent_value,
                        settings.coverSizePercent
                    ),
                    value = settings.coverSizePercent,
                    range = CustomizationSettings.MIN_COVER_SIZE_PERCENT..
                        CustomizationSettings.MAX_COVER_SIZE_PERCENT,
                    onValueChange = viewModel::updateCoverSizePercent
                )
            }
            row("cover-cache", searchAs(R.string.settings_clear_cover_cache)) {
                CoverCacheActionRow(
                    busy = clearingCoverCache,
                    onClick = { showClearCoverCacheDialog = true }
                )
            }
        }
        section("theme", theme, padding = 14.dp, name = R.string.settings_theme) {
            val themeTerms = listOfNotNull(
                searchAs(
                    R.string.settings_theme, R.string.settings_help_theme_mode, R.string.settings_theme_system,
                    R.string.settings_theme_light, R.string.settings_theme_dark, R.string.settings_theme_neon,
                    R.string.settings_theme_pro
                ),
                searchAs(R.string.settings_live_theme_background, R.string.settings_live_theme_background_desc)
                    .takeIf { liveBackground }
            ).toTypedArray()
            row("theme", *themeTerms) {
                SettingChoiceRow(
                    title = stringResource(R.string.settings_theme),
                    description = stringResource(R.string.settings_help_theme_mode),
                    onResetDefault = { preferences.themeMode = ThemeMode.SYSTEM }
                ) {
                    ThemeChip(
                        selected = themeMode == ThemeMode.SYSTEM,
                        label = stringResource(R.string.settings_theme_system),
                        onClick = { preferences.themeMode = ThemeMode.SYSTEM }
                    )
                    ThemeChip(
                        selected = themeMode == ThemeMode.LIGHT,
                        label = stringResource(R.string.settings_theme_light),
                        onClick = { preferences.themeMode = ThemeMode.LIGHT }
                    )
                    ThemeChip(
                        selected = themeMode == ThemeMode.DARK,
                        label = stringResource(R.string.settings_theme_dark),
                        onClick = { preferences.themeMode = ThemeMode.DARK }
                    )
                    ThemeChip(
                        selected = themeMode == ThemeMode.NEON,
                        label = stringResource(R.string.settings_theme_neon),
                        onClick = {
                            if (themeMode != ThemeMode.NEON) {
                                viewModel.updateTouchControlVisualStyle(TouchControlVisualStyle.MODERN)
                                preferences.themeMode = ThemeMode.NEON
                            }
                        }
                    )
                    ThemeChip(
                        selected = themeMode == ThemeMode.PRO,
                        label = stringResource(
                            if (preferences.proUnlocked) R.string.settings_theme_pro
                            else R.string.settings_theme_pro_locked
                        ),
                        enabled = preferences.proUnlocked,
                        onClick = { preferences.themeMode = ThemeMode.PRO }
                    )
                    installedThemePackages.filter { it.isSupported }.forEach { pkg ->
                        val locked = pkg.spec.requiresPro && !preferences.proUnlocked
                        val name = pkg.spec.displayName(themeLocaleTag)
                        ThemeChip(
                            selected = themeMode == ThemeMode.PACKAGE && appliedThemePackageId == pkg.id,
                            label = if (locked) "$name (Pro)" else name,
                            onClick = {
                                if (locked) onOpenProTab()
                                else preferences.applyThemePackage(pkg.id, pkg.spec.requiresPro)
                            }
                        )
                    }
                }
                StoreEntryButton(tab = "themes", horizontalPadding = 0.dp)
                LiveThemeBackgroundsToggle()
            }
        }
        section(
            "background",
            homeBackground,
            helpText = homeBackgroundHelp,
            padding = 14.dp,
            name = R.string.customization_home_background
        ) {
            row("background", searchAs(R.string.customization_background_select, R.string.settings_customization_background_help)) {
                CustomizationActionRow(
                    icon = if (settings.backgroundPath == null) {
                        Icons.Rounded.Image
                    } else {
                        Icons.Rounded.CheckCircle
                    },
                    title = stringResource(
                        if (settings.backgroundPath == null) {
                            R.string.customization_background_select
                        } else {
                            R.string.customization_background_selected
                        }
                    ),
                    subtitle = settings.backgroundPath?.let { File(it).name }
                        ?: stringResource(R.string.customization_background_default),
                    selected = settings.backgroundPath != null,
                    onClick = { backgroundPicker.safeLaunch(arrayOf("image/*", "video/*")) { context.showNoDocumentPickerMessage() } }
                )
                HubWallpaperRow(
                    backgroundPath = settings.backgroundPath,
                    contentPadding = androidx.compose.foundation.layout.PaddingValues(horizontal = 14.dp),
                    modifier = Modifier.horizontalBleed(14.dp)
                )
                StoreEntryButton(tab = "wallpapers", horizontalPadding = 0.dp)
            }
        }
        if (touch) {
            block(
                "touch-style",
                searchAs(R.string.settings_customization_touch_controls_style, R.string.settings_customization_touch_controls_help),
                searchAs(R.string.settings_customization_touch_press_effect, R.string.settings_customization_touch_press_effect_help),
                name = R.string.settings_customization_touch_controls_section
            ) {
                TouchControlStyleSection(
                    settings = settings,
                    onStyleSelected = viewModel::updateTouchControlVisualStyle,
                    onPressEffectSelected = viewModel::updateTouchControlPressEffect
                )
            }
            block("touch-store") { StoreEntryButton(tab = "controls") }
        }
        block(
            "drawer-style",
            searchAs(R.string.settings_customization_drawer_style, R.string.settings_customization_drawer_help),
            searchAs(
                R.string.settings_customization_drawer_section, R.string.nav_library, R.string.nav_vita_mode, R.string.nav_setup,
                R.string.nav_catalog, R.string.hub_title, R.string.nav_achievements, R.string.nav_profile, R.string.discord_title,
                R.string.shell_install_firmware, R.string.shell_install_content, R.string.library_refresh,
                R.string.nav_game_manager, R.string.nav_play_time, R.string.nav_save_manager, R.string.nav_save_states,
                R.string.nav_cheat_manager, R.string.translations_title, R.string.nav_settings, R.string.projects_title,
                R.string.feedback_title, R.string.settings_customization_drawer_summary
            ),
            name = R.string.settings_customization_drawer_section
        ) {
            DrawerStyleSection(
                selected = settings.drawerVisualStyle,
                onSelected = viewModel::updateDrawerVisualStyle
            ) {
                DrawerItemsEditor(
                    hidden = settings.hiddenDrawerItems,
                    order = settings.drawerItemOrder,
                    onVisibleChange = viewModel::setDrawerItemVisible,
                    onSwap = viewModel::swapDrawerItems
                )
            }
        }
        block(
            "game-menu-style",
            searchAs(R.string.settings_game_menu_layout, R.string.settings_game_menu_layout_help),
            searchAs(R.string.game_menu_motion, R.string.game_menu_motion_help),
            name = R.string.settings_game_menu_tab
        ) {
            GameMenuStyleSection(
                selected = settings.gameMenuLayoutStyle,
                onSelected = viewModel::updateGameMenuLayoutStyle
            )
        }
        if (touch) {
            block(
                "edge-handle",
                searchAs(R.string.game_menu_edge_handle, R.string.game_menu_edge_handle_desc, R.string.game_menu_edge_handle_help),
                searchAs(R.string.game_menu_handle_style),
                searchAs(
                    R.string.game_menu_handle_gestures, R.string.game_menu_handle_gestures_help_v,
                    R.string.game_menu_handle_gestures_tap_dock, R.string.game_menu_handle_gestures_pull_dock,
                    R.string.game_menu_handle_gestures_menu_only, R.string.game_menu_handle_gestures_dock_only
                ),
                searchAs(R.string.game_dock_actions_title, R.string.game_dock_actions_desc),
                searchAs(
                    R.string.game_menu_handle_side, R.string.help_input_handle_side,
                    R.string.game_menu_handle_side_right, R.string.game_menu_handle_side_left
                ),
                searchAs(R.string.game_menu_handle_size, R.string.help_input_handle_size),
                searchAs(R.string.game_menu_handle_opacity, R.string.help_input_handle_opacity),
                name = R.string.game_menu_edge_handle
            ) {
                SectionCard(title = edgeHandle, contentPadding = androidx.compose.foundation.layout.PaddingValues(SettingsSectionContentPadding)) {
                    GameMenuEdgeHandleSettingsContent()
                }
            }
        }
        section("text", textAndFonts, padding = 14.dp, name = R.string.customization_text_and_fonts) {
            row(
                "font",
                searchAs(R.string.customization_app_font, R.string.settings_help_app_font, R.string.customization_import_font, R.string.customization_import_font_hint)
            ) {
                val hubFonts = rememberHubChoices(StoreKind.FONT) { app, id -> StoreFontPacks.file(app, id) }
                // A Hub font is used through the slot of the user's own font, so that slot is not a choice of its own then.
                val storeFont by remember(preferences) { preferences.storeFont }.collectAsState(initial = null)
                val slotFontId = storeFont?.takeIf { (_, path) -> path == settings.customFontPath }?.first
                val chooseHubFont = rememberHubChooser()
                SettingChoiceRow(
                    title = stringResource(R.string.customization_app_font),
                    description = stringResource(R.string.settings_help_app_font),
                    onResetDefault = { viewModel.updateAppFont(AppFont.SYSTEM) }
                ) {
                    hubFonts.orEmpty().forEach { font ->
                        HubChoiceChip(font, selected = settings.appFont == AppFont.CUSTOM && font.id == slotFontId) { chooseHubFont(font) }
                    }
                    FontChip(
                        selected = settings.appFont == AppFont.SYSTEM,
                        label = stringResource(R.string.customization_font_system),
                        onClick = { viewModel.updateAppFont(AppFont.SYSTEM) }
                    )
                    FontChip(
                        selected = settings.appFont == AppFont.RUBIK,
                        label = "Rubik",
                        onClick = { viewModel.updateAppFont(AppFont.RUBIK) }
                    )
                    FontChip(
                        selected = settings.appFont == AppFont.EXO2,
                        label = "Exo 2",
                        onClick = { viewModel.updateAppFont(AppFont.EXO2) }
                    )
                    if (settings.customFontPath != null && !hubFonts.isInUse(slotFontId)) {
                        FontChip(
                            selected = settings.appFont == AppFont.CUSTOM,
                            label = stringResource(R.string.customization_font_custom),
                            onClick = { viewModel.updateAppFont(AppFont.CUSTOM) }
                        )
                    }
                }
                CustomizationActionRow(
                    icon = Icons.Rounded.Folder,
                    title = stringResource(R.string.customization_import_font),
                    subtitle = stringResource(R.string.customization_import_font_hint),
                    onClick = { fontPicker.safeLaunch(arrayOf("font/ttf", "font/otf", "application/x-font-ttf", "application/x-font-opentype")) { context.showNoDocumentPickerMessage() } }
                )
                StoreEntryButton(tab = "fonts", horizontalPadding = 0.dp)
            }
            row("text-size", searchAs(R.string.customization_text_size, R.string.settings_help_text_size)) {
                CustomizationSlider(
                    title = stringResource(R.string.customization_text_size),
                    help = stringResource(R.string.settings_help_text_size),
                    valueLabel = stringResource(
                        R.string.customization_percent_value,
                        settings.textSizePercent
                    ),
                    value = settings.textSizePercent,
                    range = CustomizationSettings.MIN_TEXT_SIZE_PERCENT..
                        CustomizationSettings.MAX_TEXT_SIZE_PERCENT,
                    onValueChange = viewModel::updateTextSizePercent,
                    // The font card lays its rows out at the card inset.
                    horizontalPadding = 0.dp
                )
            }
            row("interface-scale", searchAs(R.string.customization_interface_scale, R.string.settings_help_interface_scale)) {
                InterfaceScaleSlider(settings.interfaceScalePercent, viewModel::updateInterfaceScalePercent)
            }
        }
        section("animations", animationsTitle, padding = 14.dp, name = R.string.settings_animations_section) {
            row(
                "animation-speed",
                searchAs(R.string.settings_animation_speed, R.string.settings_animation_speed_help, R.string.settings_animation_off, R.string.settings_animation_very_fast, R.string.settings_animation_fast, R.string.settings_animation_normal, R.string.settings_animation_slow, R.string.settings_animation_very_slow)
            ) {
                val names = listOf(
                    R.string.settings_animation_off, R.string.settings_animation_very_fast, R.string.settings_animation_fast,
                    R.string.settings_animation_normal, R.string.settings_animation_slow, R.string.settings_animation_very_slow
                )
                SettingChoiceRow(
                    title = stringResource(R.string.settings_animation_speed),
                    description = stringResource(R.string.settings_animation_speed_help),
                    onResetDefault = { viewModel.setAnimationSpeed(AnimationSpeeds.NORMAL) }
                ) {
                    AnimationSpeeds.PRESETS.forEachIndexed { index, preset ->
                        FontChip(
                            selected = speeds.all == preset,
                            label = stringResource(names[index]),
                            onClick = { viewModel.setAnimationSpeed(preset) }
                        )
                    }
                }
            }
            row(
                "animation-separate",
                searchAs(R.string.settings_animation_separate, R.string.settings_animation_screens, R.string.settings_animation_pages, R.string.settings_animation_windows, R.string.settings_animation_game_menu, R.string.settings_animation_decorations)
            ) {
                val changed = MotionKind.entries.count { speeds.of(it) != AnimationSpeeds.NORMAL }
                FoldingListCard(
                    key = "animation-separate",
                    icon = Icons.Rounded.Speed,
                    title = stringResource(R.string.settings_animation_separate),
                    summary = if (changed == 0) stringResource(R.string.settings_animation_separate_none)
                    else stringResource(R.string.settings_animation_separate_changed, changed)
                ) {
                    val off = stringResource(R.string.settings_animation_off)
                    MotionKind.entries.forEach { kind ->
                        val speed = speeds.of(kind)
                        SettingSliderRow(
                            title = stringResource(kind.title),
                            description = stringResource(kind.help),
                            valueText = if (speed == 0f) off else "${formatTimes(speed)}x",
                            onResetDefault = { viewModel.setAnimationSpeed(kind, AnimationSpeeds.NORMAL) }
                        ) {
                            SyncedSlider(
                                value = speed,
                                onValueChange = { viewModel.setAnimationSpeed(kind, it) },
                                valueRange = 0f..AnimationSpeeds.MAX,
                                steps = 11
                            )
                        }
                    }
                }
            }
        }
        section("reset", resetTitle, padding = 14.dp, name = R.string.customization_reset_section) {
            row("reset", searchAs(R.string.customization_reset, R.string.customization_reset_description)) {
                CustomizationActionRow(
                    icon = Icons.Rounded.Restore,
                    title = stringResource(R.string.customization_reset),
                    subtitle = stringResource(R.string.customization_reset_description),
                    onClick = { showResetDialog = true }
                )
            }
        }
    }
}

private val MotionKind.title: Int
    get() = when (this) {
        MotionKind.SCREENS -> R.string.settings_animation_screens
        MotionKind.PAGES -> R.string.settings_animation_pages
        MotionKind.WINDOWS -> R.string.settings_animation_windows
        MotionKind.GAME_MENU -> R.string.settings_animation_game_menu
        MotionKind.DECORATIONS -> R.string.settings_animation_decorations
    }

private val MotionKind.help: Int
    get() = when (this) {
        MotionKind.SCREENS -> R.string.settings_animation_screens_help
        MotionKind.PAGES -> R.string.settings_animation_pages_help
        MotionKind.WINDOWS -> R.string.settings_animation_windows_help
        MotionKind.GAME_MENU -> R.string.settings_animation_game_menu_help
        MotionKind.DECORATIONS -> R.string.settings_animation_decorations_help
    }

/** 0.5, 1, 1.25: the number without the zeros a float would carry. */
private fun formatTimes(value: Float): String =
    ((value * 100).roundToInt() / 100.0).toBigDecimal().stripTrailingZeros().toPlainString()

/** X SettingsItem cover action, hosted in V's existing Customization section. */
@Composable
private fun CoverCacheActionRow(busy: Boolean, onClick: () -> Unit) {
    val label = stringResource(R.string.settings_clear_cover_cache)
    val busyLabel = stringResource(R.string.common_loading)
    val enabled = !busy
    val debouncedClick = rememberDebouncedClick(onClick = onClick)
    val interactionSource = remember { MutableInteractionSource() }
    val shape = neonShape(18.dp)
    Surface(
        modifier = Modifier
            .fillMaxWidth()
            .settingsJumpAnchor(label)
            .neonCornerAccent(accent = neonAccentColor(label.hashCode().mod(3)), markSize = 9.dp)
            .gamepadFocusableCard(
                enabled = enabled,
                shape = shape,
                interactionSource = interactionSource,
                addFocusTarget = false
            )
            .then(if (busy) Modifier.semantics { stateDescription = busyLabel } else Modifier),
        shape = shape,
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.3f),
        interactionSource = interactionSource,
        enabled = enabled,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f)),
        onClick = debouncedClick
    ) {
        Column(
            modifier = Modifier.padding(horizontal = 14.dp, vertical = 14.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Box(
                    modifier = Modifier
                        .size(38.dp)
                        .clip(neonShape(12.dp))
                        .then(
                            if (LocalNeonTheme.current) {
                                Modifier
                                    .background(if (enabled) NeonBlack else NeonBlack.copy(alpha = 0.6f))
                                    .border(1.dp, NeonBlue.copy(alpha = if (enabled) 0.35f else 0.18f), neonShape(12.dp))
                            } else {
                                Modifier.background(MaterialTheme.colorScheme.primary.copy(alpha = if (enabled) 0.1f else 0.05f))
                            }
                        ),
                    contentAlignment = Alignment.Center
                ) {
                    Icon(
                        imageVector = Icons.Rounded.DeleteOutline,
                        contentDescription = null,
                        tint = (if (LocalNeonTheme.current) NeonBlue else MaterialTheme.colorScheme.primary)
                            .copy(alpha = if (enabled) 1f else 0.5f),
                        modifier = Modifier.size(20.dp)
                    )
                }
                Spacer(Modifier.width(14.dp))
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = label,
                        style = MaterialTheme.typography.bodyLarge,
                        color = MaterialTheme.colorScheme.onSurface.copy(alpha = if (enabled) 1f else 0.5f)
                    )
                    Text(
                        text = stringResource(R.string.settings_clear_cover_cache_desc),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = if (enabled) 1f else 0.6f)
                    )
                }
            }
            if (busy) LinearProgressIndicator(modifier = Modifier.fillMaxWidth())
        }
    }
}

@Composable
private fun ThemeChip(
    selected: Boolean,
    label: String,
    enabled: Boolean = true,
    onClick: () -> Unit
) {
    FilterChip(
        colors = com.sbro.emucorev.ui.common.premiumFilterChipColors(),
        shape = neonChipShape(),
        selected = selected,
        onClick = onClick,
        enabled = enabled,
        label = { Text(label) }
    )
}

@Composable
private fun CustomizationPreview(settings: CustomizationSettings, libraryContentWidthDp: Float) {
    val windowInfo = LocalWindowInfo.current
    val containerWidthDp = libraryContentWidthDp
    val isLandscape = windowInfo.containerSize.width > windowInfo.containerSize.height
    val coverScale = settings.coverSizePercent / 100f
    val columns = remember(containerWidthDp, settings.coverSizePercent, isLandscape) {
        LibraryGridSizing.columnsForWidth(
            containerWidthDp,
            settings.coverSizePercent,
            isLandscape = isLandscape
        )
    }
    SectionCard(
        title = stringResource(R.string.customization_preview_title),
        contentPadding = androidx.compose.foundation.layout.PaddingValues(14.dp)
    ) {
        Surface(
            modifier = Modifier
                .fillMaxWidth()
                .height(210.dp),
            shape = neonShape(26.dp),
            color = MaterialTheme.colorScheme.background,
            border = BorderStroke(
                1.dp,
                MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.55f)
            )
        ) {
            Column(
                modifier = Modifier
                    .fillMaxSize()
                    .padding(18.dp),
                verticalArrangement = Arrangement.spacedBy(10.dp)
            ) {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    Text(
                        text = stringResource(R.string.app_name_emucorev),
                        modifier = Modifier.weight(1f),
                        style = MaterialTheme.typography.titleLarge.copy(fontWeight = FontWeight.Bold),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                    Surface(
                        shape = neonPillShape(),
                        color = MaterialTheme.colorScheme.primaryContainer
                    ) {
                        Text(
                            text = pluralStringResource(
                                R.plurals.customization_games_per_row,
                                columns,
                                columns
                            ),
                            modifier = Modifier.padding(horizontal = 10.dp, vertical = 6.dp),
                            style = MaterialTheme.typography.labelLarge,
                            color = MaterialTheme.colorScheme.primary
                        )
                    }
                }
                Text(
                    text = stringResource(R.string.customization_preview_subtitle),
                    modifier = Modifier.fillMaxWidth(),
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
                Row(
                    modifier = Modifier
                        .weight(1f)
                        .fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(
                        8.dp,
                        Alignment.CenterHorizontally
                    ),
                    verticalAlignment = Alignment.Bottom
                ) {
                    repeat(columns) { index ->
                        val colors = listOf(
                            Color(0xFF17345E),
                            Color(0xFF10233D),
                            Color(0xFF1E1E24),
                            Color(0xFF225C55)
                        )
                        Surface(
                            modifier = Modifier
                                .width(52.dp * coverScale)
                                .aspectRatio(GameCoverAspectRatio),
                            shape = neonShape(12.dp),
                            color = colors[index % colors.size]
                        ) {}
                    }
                }
            }
        }
    }
}

/** Everything on the screen changes with it, so the new size comes when the slider is let go. */
@Composable
private fun InterfaceScaleSlider(value: Int, onValueChange: (Int) -> Unit) {
    var shown by remember(value) { mutableIntStateOf(value) }
    Box(Modifier.staysWhenScaled()) {
        CustomizationSlider(
            title = stringResource(R.string.customization_interface_scale),
            help = stringResource(R.string.settings_help_interface_scale),
            valueLabel = stringResource(R.string.customization_percent_value, shown),
            value = shown,
            range = CustomizationSettings.MIN_INTERFACE_SCALE_PERCENT..CustomizationSettings.MAX_INTERFACE_SCALE_PERCENT,
            onValueChange = { shown = it },
            // The font card lays its rows out at the card inset.
            horizontalPadding = 0.dp,
            onValueChangeFinished = { if (shown != value) onValueChange(shown) }
        )
    }
}

@Composable
private fun CustomizationSlider(
    title: String,
    help: String,
    valueLabel: String,
    value: Int,
    range: IntRange,
    onValueChange: (Int) -> Unit,
    horizontalPadding: Dp = SettingsRowHorizontalPadding,
    onValueChangeFinished: (() -> Unit)? = null
) {
    // Same layout as the other slider rows of Settings (SettingSliderRow): row inset, title, value.
    val sliderFocus = remember { SliderFocus() }
    Column(
        modifier = Modifier.fillMaxWidth().padding(horizontal = horizontalPadding, vertical = 8.dp)
            .settingsJumpAnchor(title, (-8).dp).sliderGroup(sliderFocus)
    ) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            com.sbro.emucorev.ui.common.TitleWithHelp(
                text = title,
                helpText = help,
                style = MaterialTheme.typography.bodyLarge,
                color = MaterialTheme.colorScheme.onSurface,
                modifier = Modifier.weight(1f).sliderHelp(sliderFocus)
            )
        }
        Text(
            text = valueLabel,
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.primary,
            fontWeight = FontWeight.Medium
        )
        Spacer(Modifier.height(4.dp))
        SyncedSlider(
            value = value.toFloat(),
            onValueChange = { raw ->
                val stepped = ((raw.toInt() + 2) / 5) * 5
                onValueChange(stepped.coerceIn(range))
            },
            valueRange = range.first.toFloat()..range.last.toFloat(),
            steps = ((range.last - range.first) / 5 - 1).coerceAtLeast(0),
            onValueChangeFinished = onValueChangeFinished
        )
    }
}

@Composable
private fun FontChip(
    selected: Boolean,
    label: String,
    onClick: () -> Unit
) {
    FilterChip(
        colors = com.sbro.emucorev.ui.common.premiumFilterChipColors(),
        shape = neonChipShape(),
        selected = selected,
        onClick = onClick,
        label = { Text(label) }
    )
}

@Composable
private fun CustomizationActionRow(
    icon: androidx.compose.ui.graphics.vector.ImageVector,
    title: String,
    subtitle: String,
    selected: Boolean = false,
    onClick: () -> Unit
) {
    val accent = if (selected) Color(0xFF4FC3A1) else MaterialTheme.colorScheme.primary
    val interactionSource = remember { MutableInteractionSource() }
    val shape = neonShape(18.dp)
    Surface(
        modifier = Modifier
            .fillMaxWidth()
            .settingsJumpAnchor(title)
            .gamepadFocusableCard(shape = shape, interactionSource = interactionSource, addFocusTarget = false)
            .clickable(interactionSource = interactionSource, indication = null, onClick = onClick),
        shape = shape,
        color = if (selected) {
            accent.copy(alpha = 0.12f)
        } else {
            MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.22f)
        },
        border = if (selected) BorderStroke(2.dp, accent.copy(alpha = 0.72f)) else null
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 14.dp, vertical = 10.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Surface(
                modifier = Modifier.size(38.dp),
                shape = neonShape(12.dp),
                color = accent.copy(alpha = 0.10f)
            ) {
                Box(contentAlignment = Alignment.Center) {
                    Icon(icon, contentDescription = null, tint = accent, modifier = Modifier.size(20.dp))
                }
            }
            Spacer(Modifier.width(14.dp))
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = title,
                    style = MaterialTheme.typography.bodyLarge
                )
                Text(
                    text = subtitle,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        }
    }
}
