// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.navigation

import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.focus.FocusDirection
import androidx.compose.foundation.focusGroup
import android.view.KeyEvent as AndroidKeyEvent
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsFocusedAsState
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.text.style.TextOverflow
import android.annotation.SuppressLint
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.focusable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsIgnoringVisibility
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import com.sbro.emucorev.core.LocalTvUiEnvironment
import com.sbro.emucorev.tv.TvMenuItem
import com.sbro.emucorev.tv.TvMenuSection
import com.sbro.emucorev.tv.TvShell
import com.sbro.emucorev.tv.rememberTvFilesMenuItem
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.neon.neonShapeCorners
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.AccountCircle
import androidx.compose.material.icons.rounded.Apps
import androidx.compose.material.icons.rounded.AutoFixHigh
import androidx.compose.material.icons.rounded.EmojiEvents
import androidx.compose.material.icons.rounded.Feedback
import androidx.compose.material.icons.rounded.Forum
import androidx.compose.material.icons.rounded.Games
import androidx.compose.material.icons.rounded.History
import androidx.compose.material.icons.rounded.Inventory2
import androidx.compose.material.icons.rounded.QueryStats
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material.icons.rounded.Save
import androidx.compose.material.icons.rounded.Newspaper
import androidx.compose.material.icons.rounded.Search
import androidx.compose.material.icons.rounded.Settings
import androidx.compose.material.icons.rounded.SettingsEthernet
import androidx.compose.material.icons.rounded.SystemUpdateAlt
import androidx.compose.material.icons.rounded.Translate
import androidx.compose.material.icons.rounded.Tune
import androidx.compose.material.icons.rounded.VideogameAsset
import androidx.compose.material3.DrawerValue
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalDrawerSheet
import androidx.compose.material3.ModalNavigationDrawer
import com.sbro.emucorev.ui.theme.style.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.rememberDrawerState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.material.icons.rounded.Restore
import androidx.compose.runtime.setValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.R
import com.sbro.emucorev.core.CHEATS_ENABLED
import com.sbro.emucorev.data.DrawerGroupId
import com.sbro.emucorev.data.DrawerItemId
import com.sbro.emucorev.core.ProPurchaseManager
import com.sbro.emucorev.data.DrawerVisualStyle
import com.sbro.emucorev.ui.common.rememberDebouncedClick
import com.sbro.emucorev.ui.theme.LocalCustomizationSettings
import com.sbro.emucorev.ui.theme.shouldUseExpandedShell
import kotlinx.coroutines.launch
import com.sbro.emucorev.ui.common.fadingVerticalScroll
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.foundation.gestures.LocalBringIntoViewSpec
import androidx.compose.foundation.gestures.BringIntoViewSpec
import androidx.compose.foundation.ExperimentalFoundationApi

enum class PrimaryDestination {
    Home, Setup, Library, MyLists, GameManager, PlayTime, Achievements, SaveData, SaveStates, Translations, CheatManager, Search, Settings, Profile, Discord, Feedback, Projects, Hub
}

/** Opens the "Our other projects" screen from the drawer; null hides the drawer entry. */
val LocalOpenProjects = staticCompositionLocalOf<(() -> Unit)?> { null }

/** Opens the Hub (news and Store) from the drawer; null hides the drawer entry. */
val LocalOpenHub = staticCompositionLocalOf<(() -> Unit)?> { null }

/** Opens the manager of translations from the drawer; null hides the drawer entry. */
val LocalOpenTranslations = staticCompositionLocalOf<(() -> Unit)?> { null }

/** Starts the PS Vita mode (the console's own Home); null in a build without it, which hides the drawer entry. */
val LocalOpenVitaMode = staticCompositionLocalOf<(() -> Unit)?> { null }

/** Puts every setting back to its default after the question that the drawer asks; null hides the drawer entry. */
val LocalResetAllSettings = staticCompositionLocalOf<(() -> Unit)?> { null }

private enum class MobileLeadingAction {
    Drawer,
    Back
}

private val LocalDrawerVisualStyle = staticCompositionLocalOf { DrawerVisualStyle.CLASSIC }

@OptIn(ExperimentalLayoutApi::class)
@SuppressLint("ConfigurationScreenWidthHeight")
@Composable
fun AdaptiveShell(
    selected: PrimaryDestination,
    immersiveContent: Boolean = false,
    onNavigateSetup: () -> Unit,
    onNavigateLibrary: () -> Unit,
    onNavigateGameManager: () -> Unit,
    onNavigatePlayTime: () -> Unit,
    onNavigateAchievements: () -> Unit,
    onNavigateSaveData: () -> Unit,
    onNavigateSaveStates: () -> Unit = {},
    onNavigateCheatManager: () -> Unit,
    onNavigateSearch: () -> Unit,
    onNavigateSettings: () -> Unit,
    onNavigateProfile: () -> Unit = {},
    onNavigateDiscord: () -> Unit = {},

    onNavigateFeedback: () -> Unit = {},
    onBackClick: (() -> Unit)? = null,
    onInstallFirmware: (() -> Unit)? = null,
    onInstallContent: (() -> Unit)? = null,
    onRefreshLibrary: (() -> Unit)? = null,
    content: @Composable ((() -> Unit)?) -> Unit
) {
    val drawerVisualStyle = LocalCustomizationSettings.current.drawerVisualStyle
    if (LocalTvUiEnvironment.current.enabled) {
        val context = LocalContext.current
        val proState by remember(context) { ProPurchaseManager.getInstance(context) }.state.collectAsState()
        val openProjects = LocalOpenProjects.current
        val openHub = LocalOpenHub.current
        val openVitaMode = LocalOpenVitaMode.current
        val openTranslations = LocalOpenTranslations.current
        val resetAllSettings = LocalResetAllSettings.current
        var showResetDialog by remember { mutableStateOf(false) }
        val customization = LocalCustomizationSettings.current
        val actions = mapOf(
            DrawerItemId.LIBRARY to onNavigateLibrary,
            DrawerItemId.VITA_MODE to openVitaMode,
            DrawerItemId.SETUP to onNavigateSetup,
            DrawerItemId.CATALOG_SEARCH to onNavigateSearch,
            DrawerItemId.HUB to openHub,
            DrawerItemId.ACHIEVEMENTS to onNavigateAchievements,
            DrawerItemId.PROFILE to onNavigateProfile,
            DrawerItemId.DISCORD to onNavigateDiscord,
            DrawerItemId.INSTALL_FIRMWARE to onInstallFirmware,
            DrawerItemId.INSTALL_CONTENT to onInstallContent,
            DrawerItemId.REFRESH_LIBRARY to onRefreshLibrary,
            DrawerItemId.GAME_MANAGER to onNavigateGameManager,
            DrawerItemId.PLAY_TIME to onNavigatePlayTime,
            DrawerItemId.SAVE_DATA to onNavigateSaveData,
            DrawerItemId.SAVE_STATES to onNavigateSaveStates,
            DrawerItemId.CHEAT_MANAGER to onNavigateCheatManager.takeIf { CHEATS_ENABLED },
            DrawerItemId.TRANSLATIONS to openTranslations,
            DrawerItemId.APP_SETTINGS to onNavigateSettings,
            DrawerItemId.PROJECTS to openProjects,
            DrawerItemId.FEEDBACK to onNavigateFeedback,
            DrawerItemId.RESET_SETTINGS to resetAllSettings?.let { { showResetDialog = true } }
        )
        @Composable
        fun items(group: DrawerGroupId): List<TvMenuItem> =
            group.shown(customization.drawerItemOrder, customization.hiddenDrawerItems, actions).map { (id, action) ->
                TvMenuItem(
                    drawerItemIcon(id), drawerItemLabel(id), selected = id.destination == selected,
                    destructive = id == DrawerItemId.RESET_SETTINGS, onClick = action
                )
            }
        TvShell(
            sections = listOf(
                TvMenuSection(stringResource(DrawerGroupId.QUICK.title), items(DrawerGroupId.QUICK)),
                // A TV has the library's own actions and its files with the setup ones.
                TvMenuSection(
                    stringResource(DrawerGroupId.SETUP.title),
                    items(DrawerGroupId.SETUP) + items(DrawerGroupId.LIBRARY) + listOfNotNull(rememberTvFilesMenuItem())
                ),
                TvMenuSection(stringResource(DrawerGroupId.TOOLS.title), items(DrawerGroupId.TOOLS)),
                TvMenuSection(stringResource(DrawerGroupId.APP.title), items(DrawerGroupId.APP))
            ).filter { it.items.isNotEmpty() },
            menuEnabled = !immersiveContent,
            logo = if (proState.isProUnlocked) R.drawable.ic_drawer_app_pro else R.drawable.ic_drawer_app,
            itemShape = neonShape(if (drawerVisualStyle == DrawerVisualStyle.COMPACT) 12.dp else 18.dp),
            content = { content(null) }
        )
        if (showResetDialog && resetAllSettings != null) {
            ResetSettingsDialog(resetAllSettings) { showResetDialog = false }
        }
        return
    }
    val navContent: @Composable () -> Unit = {
        SideNavigation(
            selected = selected,
            onNavigateSetup = onNavigateSetup,
            onNavigateLibrary = onNavigateLibrary,
            onNavigateGameManager = onNavigateGameManager,
            onNavigatePlayTime = onNavigatePlayTime,
            onNavigateAchievements = onNavigateAchievements,
            onNavigateSaveData = onNavigateSaveData,
            onNavigateSaveStates = onNavigateSaveStates,
            onNavigateCheatManager = onNavigateCheatManager,
            onNavigateSearch = onNavigateSearch,
            onNavigateSettings = onNavigateSettings,
            onNavigateProfile = onNavigateProfile,
            onNavigateDiscord = onNavigateDiscord,

            onNavigateFeedback = onNavigateFeedback,
            onInstallFirmware = onInstallFirmware,
            onInstallContent = onInstallContent,
            onRefreshLibrary = onRefreshLibrary,
            drawerVisualStyle = drawerVisualStyle,
            onCloseDrawer = { }
        )
    }
    val configuration = LocalConfiguration.current
    val isWide = configuration.shouldUseExpandedShell()

    if (isWide) {
        Row(
            modifier = Modifier
                .fillMaxSize()
                .background(MaterialTheme.colorScheme.background)
        ) {
            Box(
                modifier = Modifier
                    .fillMaxHeight()
                    .width(
                        if (immersiveContent) 0.dp else when (drawerVisualStyle) {
                            DrawerVisualStyle.COMPACT -> 272.dp
                            DrawerVisualStyle.CONSOLE -> 348.dp
                            else -> 320.dp
                        }
                    )
                    .padding(start = if (immersiveContent) 0.dp else 12.dp, top = 12.dp, bottom = 12.dp)
            ) {
                if (!immersiveContent) navContent()
            }
            Box(
                modifier = Modifier
                    .weight(1f)
                    .fillMaxHeight()
            ) {
                content(null)
            }
        }
    } else {
        CompactAdaptiveShell(
            selected = selected,
            immersiveContent = immersiveContent,
            onNavigateSetup = onNavigateSetup,
            onNavigateLibrary = onNavigateLibrary,
            onNavigateGameManager = onNavigateGameManager,
            onNavigatePlayTime = onNavigatePlayTime,
            onNavigateAchievements = onNavigateAchievements,
            onNavigateSaveData = onNavigateSaveData,
            onNavigateSaveStates = onNavigateSaveStates,
            onNavigateCheatManager = onNavigateCheatManager,
            onNavigateSearch = onNavigateSearch,
            onNavigateSettings = onNavigateSettings,
            onNavigateProfile = onNavigateProfile,
            onNavigateDiscord = onNavigateDiscord,

            onNavigateFeedback = onNavigateFeedback,
            onBackClick = onBackClick,
            onInstallFirmware = onInstallFirmware,
            onInstallContent = onInstallContent,
            onRefreshLibrary = onRefreshLibrary,
            drawerVisualStyle = drawerVisualStyle,
            content = content
        )
    }
}

@OptIn(ExperimentalLayoutApi::class)
@SuppressLint("ConfigurationScreenWidthHeight")
@Composable
private fun CompactAdaptiveShell(
    selected: PrimaryDestination,
    immersiveContent: Boolean,
    onNavigateSetup: () -> Unit,
    onNavigateLibrary: () -> Unit,
    onNavigateGameManager: () -> Unit,
    onNavigatePlayTime: () -> Unit,
    onNavigateAchievements: () -> Unit,
    onNavigateSaveData: () -> Unit,
    onNavigateSaveStates: () -> Unit,
    onNavigateCheatManager: () -> Unit,
    onNavigateSearch: () -> Unit,
    onNavigateSettings: () -> Unit,
    onNavigateProfile: () -> Unit,
    onNavigateDiscord: () -> Unit,
    onNavigateFeedback: () -> Unit,
    onBackClick: (() -> Unit)?,
    onInstallFirmware: (() -> Unit)?,
    onInstallContent: (() -> Unit)?,
    onRefreshLibrary: (() -> Unit)?,
    drawerVisualStyle: DrawerVisualStyle,
    content: @Composable ((() -> Unit)?) -> Unit
) {
    val configuration = LocalConfiguration.current
    val statusPadding = WindowInsets.statusBarsIgnoringVisibility.asPaddingValues().calculateTopPadding()
    val isLandscapeCompact = configuration.screenWidthDp > configuration.screenHeightDp
    val drawerWidthFraction = when {
        drawerVisualStyle == DrawerVisualStyle.COMPACT && isLandscapeCompact -> 0.40f
        drawerVisualStyle == DrawerVisualStyle.COMPACT -> 0.66f
        drawerVisualStyle == DrawerVisualStyle.CONSOLE && isLandscapeCompact -> 0.58f
        drawerVisualStyle == DrawerVisualStyle.CONSOLE -> 0.82f
        isLandscapeCompact -> 0.54f
        else -> 0.74f
    }
    val drawerTopPadding = maxOf(statusPadding, 32.dp)
    val drawerState = rememberDrawerState(initialValue = DrawerValue.Closed)
    val scope = rememberCoroutineScope()

    val mobileLeadingAction = if (selected != PrimaryDestination.Home && onBackClick != null) {
        MobileLeadingAction.Back
    } else {
        MobileLeadingAction.Drawer
    }
    val leadingActionClick = when (mobileLeadingAction) {
        MobileLeadingAction.Drawer -> rememberDebouncedClick {
            scope.launch {
                if (drawerState.isClosed) drawerState.open() else drawerState.close()
            }
        }
        MobileLeadingAction.Back -> {
            { onBackClick?.invoke(); Unit }
        }
    }

    LaunchedEffect(selected, mobileLeadingAction) {
        if (drawerState.isOpen) drawerState.close()
    }

    BackHandler(enabled = drawerState.isOpen) {
        scope.launch { drawerState.close() }
    }

    ModalNavigationDrawer(
        drawerState = drawerState,
        gesturesEnabled = !immersiveContent && mobileLeadingAction == MobileLeadingAction.Drawer,
        scrimColor = MaterialTheme.colorScheme.scrim.copy(alpha = 0.42f),
        drawerContent = {
            ModalDrawerSheet(
                modifier = Modifier
                    .fillMaxHeight()
                    .fillMaxWidth(drawerWidthFraction)
                    .widthIn(min = 292.dp, max = 360.dp),
                drawerShape = when (drawerVisualStyle) {
                    DrawerVisualStyle.COMPACT -> neonShapeCorners(topEnd = 12.dp, bottomEnd = 12.dp)
                    DrawerVisualStyle.GLASS -> neonShapeCorners(topEnd = 38.dp, bottomEnd = 38.dp)
                    DrawerVisualStyle.CONSOLE -> neonShape(0.dp)
                    DrawerVisualStyle.CLASSIC -> neonShapeCorners(topEnd = 30.dp, bottomEnd = 30.dp)
                },
                drawerContainerColor = when (drawerVisualStyle) {
                    DrawerVisualStyle.GLASS -> MaterialTheme.colorScheme.surface.copy(alpha = 0.88f)
                    DrawerVisualStyle.CONSOLE -> MaterialTheme.colorScheme.surfaceContainerLowest
                    else -> MaterialTheme.colorScheme.surface
                },
                drawerContentColor = MaterialTheme.colorScheme.onSurface,
                drawerTonalElevation = 6.dp,
                windowInsets = WindowInsets(0, 0, 0, 0)
            ) {
                SideNavigation(
                    selected = selected,
                    onNavigateSetup = onNavigateSetup,
                    onNavigateLibrary = onNavigateLibrary,
                    onNavigateGameManager = onNavigateGameManager,
                    onNavigatePlayTime = onNavigatePlayTime,
                    onNavigateAchievements = onNavigateAchievements,
                    onNavigateSaveData = onNavigateSaveData,
                    onNavigateSaveStates = onNavigateSaveStates,
            onNavigateCheatManager = onNavigateCheatManager,
                    onNavigateSearch = onNavigateSearch,
                    onNavigateSettings = onNavigateSettings,
                    onNavigateProfile = onNavigateProfile,
            onNavigateDiscord = onNavigateDiscord,

                    onNavigateFeedback = onNavigateFeedback,
                    onInstallFirmware = onInstallFirmware,
                    onInstallContent = onInstallContent,
                    onRefreshLibrary = onRefreshLibrary,
                    drawerVisualStyle = drawerVisualStyle,
                    wrapInSurface = false,
                    topInset = drawerTopPadding,
                    onCloseDrawer = { scope.launch { drawerState.snapTo(DrawerValue.Closed) } }
                )
            }
        }
    ) {
        Box(modifier = Modifier.fillMaxSize()) {
            content(
                if (mobileLeadingAction == MobileLeadingAction.Drawer) leadingActionClick else null
            )
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun SideNavigation(
    selected: PrimaryDestination,
    onNavigateSetup: () -> Unit,
    onNavigateLibrary: () -> Unit,
    onNavigateGameManager: () -> Unit,
    onNavigatePlayTime: () -> Unit,
    onNavigateAchievements: () -> Unit,
    onNavigateSaveData: () -> Unit,
    onNavigateSaveStates: () -> Unit,
    onNavigateCheatManager: () -> Unit,
    onNavigateSearch: () -> Unit,
    onNavigateSettings: () -> Unit,
    onNavigateProfile: () -> Unit,
    onNavigateDiscord: () -> Unit,
    onNavigateFeedback: () -> Unit,
    onInstallFirmware: (() -> Unit)?,
    onInstallContent: (() -> Unit)?,
    onRefreshLibrary: (() -> Unit)?,
    drawerVisualStyle: DrawerVisualStyle,
    wrapInSurface: Boolean = true,
    topInset: Dp = WindowInsets.statusBarsIgnoringVisibility.asPaddingValues().calculateTopPadding(),
    onCloseDrawer: () -> Unit
) {
    val context = LocalContext.current
    val proManager = remember(context) { ProPurchaseManager.getInstance(context) }
    val proState by proManager.state.collectAsState()
    val drawerInset = when (drawerVisualStyle) {
        DrawerVisualStyle.COMPACT -> 12.dp
        DrawerVisualStyle.CONSOLE -> 22.dp
        else -> 18.dp
    }
    val drawerBottomInset = WindowInsets.navigationBars.asPaddingValues().calculateBottomPadding()
    val drawerBottomPadding = drawerInset + if (wrapInSurface) {
        drawerBottomInset
    } else {
        maxOf(drawerBottomInset, 18.dp)
    }

    val navigateLibrary = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateLibrary()
    }
    val navigateSetup = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateSetup()
    }
    val navigateSearch = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateSearch()
    }
    val navigateGameManager = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateGameManager()
    }
    val navigatePlayTime = rememberDebouncedClick {
        onCloseDrawer()
        onNavigatePlayTime()
    }
    val navigateAchievements = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateAchievements()
    }
    val navigateSaveData = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateSaveData()
    }
    val navigateSaveStates = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateSaveStates()
    }
    val navigateCheatManager = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateCheatManager()
    }
    val navigateSettings = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateSettings()
    }
    val navigateProfile = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateProfile()
    }
    val navigateDiscord = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateDiscord()
    }
    val openProjects = LocalOpenProjects.current
    val navigateProjects = openProjects?.let {
        rememberDebouncedClick {
            onCloseDrawer()
            it()
        }
    }
    val openTranslations = LocalOpenTranslations.current
    val navigateTranslations = openTranslations?.let {
        rememberDebouncedClick {
            onCloseDrawer()
            it()
        }
    }
    val openVitaMode = LocalOpenVitaMode.current
    val startVitaMode = openVitaMode?.let {
        rememberDebouncedClick {
            onCloseDrawer()
            it()
        }
    }
    val openHub = LocalOpenHub.current
    val navigateHub = openHub?.let {
        rememberDebouncedClick {
            onCloseDrawer()
            it()
        }
    }
    val navigateFeedback = rememberDebouncedClick {
        onCloseDrawer()
        onNavigateFeedback()
    }
    val installFirmware = onInstallFirmware?.let {
        rememberDebouncedClick {
            onCloseDrawer()
            it()
        }
    }
    val installContent = onInstallContent?.let {
        rememberDebouncedClick {
            onCloseDrawer()
            it()
        }
    }
    val refreshLibrary = onRefreshLibrary?.let {
        rememberDebouncedClick {
            onCloseDrawer()
            it()
        }
    }
    val onResetAllSettings = LocalResetAllSettings.current
    var showResetDialog by rememberSaveable { mutableStateOf(false) }
    val resetAllSettings = onResetAllSettings?.let {
        rememberDebouncedClick { showResetDialog = true }
    }
    val customization = LocalCustomizationSettings.current
    val actions = mapOf(
        DrawerItemId.LIBRARY to navigateLibrary,
        DrawerItemId.VITA_MODE to startVitaMode,
        DrawerItemId.SETUP to navigateSetup,
        DrawerItemId.CATALOG_SEARCH to navigateSearch,
        DrawerItemId.HUB to navigateHub,
        DrawerItemId.ACHIEVEMENTS to navigateAchievements,
        DrawerItemId.PROFILE to navigateProfile,
        DrawerItemId.DISCORD to navigateDiscord,
        DrawerItemId.INSTALL_FIRMWARE to installFirmware,
        DrawerItemId.INSTALL_CONTENT to installContent,
        DrawerItemId.REFRESH_LIBRARY to refreshLibrary,
        DrawerItemId.GAME_MANAGER to navigateGameManager,
        DrawerItemId.PLAY_TIME to navigatePlayTime,
        DrawerItemId.SAVE_DATA to navigateSaveData,
        DrawerItemId.SAVE_STATES to navigateSaveStates,
        DrawerItemId.CHEAT_MANAGER to navigateCheatManager.takeIf { CHEATS_ENABLED },
        DrawerItemId.TRANSLATIONS to navigateTranslations,
        DrawerItemId.APP_SETTINGS to navigateSettings,
        DrawerItemId.PROJECTS to navigateProjects,
        DrawerItemId.FEEDBACK to navigateFeedback,
        DrawerItemId.RESET_SETTINGS to resetAllSettings
    )
    val groups = DrawerGroupId.entries
        .map { it to it.shown(customization.drawerItemOrder, customization.hiddenDrawerItems, actions) }
        .filter { (_, items) -> items.isNotEmpty() }

    // With a remote or a gamepad, focus scrolls the drawer only until the focused row touches the edge, so the
    // last row sat flush against the bottom with its padding out of view. Rows come into view with a margin
    // instead, which also reveals the padding at either end.
    val focusMargin = with(LocalDensity.current) { (drawerInset + drawerBottomInset + 16.dp).toPx() }
    val drawerBringIntoView = remember(focusMargin) { MarginBringIntoViewSpec(focusMargin) }
    val content: @Composable () -> Unit = {
        Column(
            modifier = Modifier
                .fillMaxHeight()
                .fadingVerticalScroll(rememberScrollState())
                .padding(
                    start = drawerInset,
                    end = drawerInset,
                    top = drawerInset + topInset + 4.dp,
                    bottom = drawerBottomPadding
                ),
            verticalArrangement = Arrangement.spacedBy(14.dp)
        ) {
            Row(
                modifier = Modifier.padding(start = 6.dp, end = 6.dp),
                verticalAlignment = Alignment.CenterVertically
            ) {
                Image(
                    painter = painterResource(
                        if (proState.isProUnlocked) {
                            R.drawable.ic_drawer_app_pro
                        } else {
                            R.drawable.ic_drawer_app
                        }
                    ),
                    contentDescription = null,
                    modifier = Modifier
                        .size(52.dp)
                        .clip(CircleShape)
                )
                Text(
                    text = stringResource(R.string.app_name_emucorev),
                    style = MaterialTheme.typography.headlineSmall,
                    color = MaterialTheme.colorScheme.onSurface,
                    modifier = Modifier
                        .weight(1f)
                        .padding(start = 14.dp)
                )
            }
            groups.forEachIndexed { index, (group, items) ->
                if (index > 0) {
                    HorizontalDivider(
                        thickness = 1.dp,
                        color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.45f)
                    )
                }
                DrawerSectionTitle(stringResource(group.title))
                items.forEach { (id, action) ->
                    key(id) {
                        ShellItem(
                            icon = drawerItemIcon(id),
                            label = drawerItemLabel(id),
                            selected = id.destination == selected,
                            destructive = id == DrawerItemId.RESET_SETTINGS,
                            onClick = action
                        )
                    }
                }
            }
        }
    }

    if (showResetDialog && onResetAllSettings != null) {
        ResetSettingsDialog(
            onReset = {
                onCloseDrawer()
                onResetAllSettings()
            },
            onClose = { showResetDialog = false }
        )
    }
    CompositionLocalProvider(
        LocalDrawerVisualStyle provides drawerVisualStyle,
        LocalBringIntoViewSpec provides drawerBringIntoView
    ) {
        if (wrapInSurface) {
            Surface(
                // Beside the page, so only sideways: up and down from the page must not end up here.
                modifier = Modifier
                    .fillMaxHeight()
                    .focusProperties {
                        onEnter = {
                            if (requestedFocusDirection == FocusDirection.Up || requestedFocusDirection == FocusDirection.Down) {
                                cancelFocusChange()
                            }
                        }
                    }
                    .focusGroup(),
                shape = when (drawerVisualStyle) {
                    DrawerVisualStyle.COMPACT -> neonShape(14.dp)
                    DrawerVisualStyle.GLASS -> neonShape(36.dp)
                    DrawerVisualStyle.CONSOLE -> neonShape(8.dp)
                    DrawerVisualStyle.CLASSIC -> neonShape(30.dp)
                },
                color = when (drawerVisualStyle) {
                    DrawerVisualStyle.GLASS -> MaterialTheme.colorScheme.surface.copy(alpha = 0.86f)
                    DrawerVisualStyle.CONSOLE -> MaterialTheme.colorScheme.surfaceContainerLowest
                    else -> MaterialTheme.colorScheme.surface
                },
                tonalElevation = if (drawerVisualStyle == DrawerVisualStyle.COMPACT) 0.dp else 2.dp
            ) {
                content()
            }
        } else {
            content()
        }
    }
}



/** What of a group is on the screen: not hidden, and with something to do here. */
private fun DrawerGroupId.shown(
    order: List<DrawerItemId>,
    hidden: Set<DrawerItemId>,
    actions: Map<DrawerItemId, (() -> Unit)?>
): List<Pair<DrawerItemId, () -> Unit>> = ordered(order).mapNotNull { id ->
    actions[id]?.takeIf { id.required || id !in hidden }?.let { id to it }
}

/** The page an item opens, lit in the drawer while it is on the screen; null for an action. */
private val DrawerItemId.destination: PrimaryDestination?
    get() = when (this) {
        DrawerItemId.LIBRARY -> PrimaryDestination.Library
        DrawerItemId.SETUP -> PrimaryDestination.Setup
        DrawerItemId.CATALOG_SEARCH -> PrimaryDestination.Search
        DrawerItemId.HUB -> PrimaryDestination.Hub
        DrawerItemId.ACHIEVEMENTS -> PrimaryDestination.Achievements
        DrawerItemId.PROFILE -> PrimaryDestination.Profile
        DrawerItemId.DISCORD -> PrimaryDestination.Discord
        DrawerItemId.GAME_MANAGER -> PrimaryDestination.GameManager
        DrawerItemId.PLAY_TIME -> PrimaryDestination.PlayTime
        DrawerItemId.SAVE_DATA -> PrimaryDestination.SaveData
        DrawerItemId.SAVE_STATES -> PrimaryDestination.SaveStates
        DrawerItemId.CHEAT_MANAGER -> PrimaryDestination.CheatManager
        DrawerItemId.TRANSLATIONS -> PrimaryDestination.Translations
        DrawerItemId.APP_SETTINGS -> PrimaryDestination.Settings
        DrawerItemId.PROJECTS -> PrimaryDestination.Projects
        DrawerItemId.FEEDBACK -> PrimaryDestination.Feedback
        DrawerItemId.VITA_MODE, DrawerItemId.INSTALL_FIRMWARE, DrawerItemId.INSTALL_CONTENT, DrawerItemId.REFRESH_LIBRARY,
        DrawerItemId.RESET_SETTINGS -> null
    }

internal val DrawerGroupId.title: Int
    get() = when (this) {
        DrawerGroupId.QUICK -> R.string.shell_quick_actions
        DrawerGroupId.SETUP -> R.string.shell_setup_section
        DrawerGroupId.LIBRARY -> R.string.shell_library_section
        DrawerGroupId.TOOLS -> R.string.shell_tools_section
        DrawerGroupId.APP -> R.string.shell_app_section
    }

internal fun drawerItemIcon(item: DrawerItemId): ImageVector = when (item) {
    DrawerItemId.LIBRARY -> Icons.Rounded.Games
    DrawerItemId.VITA_MODE -> Icons.Rounded.VideogameAsset
    DrawerItemId.SETUP -> Icons.Rounded.SettingsEthernet
    DrawerItemId.CATALOG_SEARCH -> Icons.Rounded.Search
    DrawerItemId.HUB -> Icons.Rounded.Newspaper
    DrawerItemId.ACHIEVEMENTS -> Icons.Rounded.EmojiEvents
    DrawerItemId.PROFILE -> Icons.Rounded.AccountCircle
    DrawerItemId.DISCORD -> Icons.Rounded.Forum
    DrawerItemId.INSTALL_FIRMWARE -> Icons.Rounded.SystemUpdateAlt
    DrawerItemId.INSTALL_CONTENT -> Icons.Rounded.Inventory2
    DrawerItemId.REFRESH_LIBRARY -> Icons.Rounded.Refresh
    DrawerItemId.GAME_MANAGER -> Icons.Rounded.Tune
    DrawerItemId.PLAY_TIME -> Icons.Rounded.QueryStats
    DrawerItemId.SAVE_DATA -> Icons.Rounded.Save
    DrawerItemId.SAVE_STATES -> Icons.Rounded.History
    DrawerItemId.CHEAT_MANAGER -> Icons.Rounded.AutoFixHigh
    DrawerItemId.TRANSLATIONS -> Icons.Rounded.Translate
    DrawerItemId.APP_SETTINGS -> Icons.Rounded.Settings
    DrawerItemId.PROJECTS -> Icons.Rounded.Apps
    DrawerItemId.FEEDBACK -> Icons.Rounded.Feedback
    DrawerItemId.RESET_SETTINGS -> Icons.Rounded.Restore
}

@Composable
internal fun drawerItemLabel(item: DrawerItemId): String = stringResource(
    when (item) {
        DrawerItemId.LIBRARY -> R.string.nav_library
        DrawerItemId.VITA_MODE -> R.string.nav_vita_mode
        DrawerItemId.SETUP -> R.string.nav_setup
        DrawerItemId.CATALOG_SEARCH -> R.string.nav_catalog
        DrawerItemId.HUB -> R.string.hub_title
        DrawerItemId.ACHIEVEMENTS -> R.string.nav_achievements
        DrawerItemId.PROFILE -> R.string.nav_profile
        DrawerItemId.DISCORD -> R.string.discord_title
        DrawerItemId.INSTALL_FIRMWARE -> R.string.shell_install_firmware
        DrawerItemId.INSTALL_CONTENT -> R.string.shell_install_content
        DrawerItemId.REFRESH_LIBRARY -> R.string.library_refresh
        DrawerItemId.GAME_MANAGER -> R.string.nav_game_manager
        DrawerItemId.PLAY_TIME -> R.string.nav_play_time
        DrawerItemId.SAVE_DATA -> R.string.nav_save_manager
        DrawerItemId.SAVE_STATES -> R.string.nav_save_states
        DrawerItemId.CHEAT_MANAGER -> R.string.nav_cheat_manager
        DrawerItemId.TRANSLATIONS -> R.string.translations_title
        DrawerItemId.APP_SETTINGS -> R.string.nav_settings
        DrawerItemId.PROJECTS -> R.string.projects_title
        DrawerItemId.FEEDBACK -> R.string.feedback_title
        DrawerItemId.RESET_SETTINGS -> R.string.settings_reset_all_action
    }
)

/** Asks once more before every setting goes back to its default. */
@Composable
private fun ResetSettingsDialog(onReset: () -> Unit, onClose: () -> Unit) {
    com.sbro.emucorev.ui.common.DestructiveConfirmDialog(
        title = stringResource(R.string.settings_reset_all_action),
        message = stringResource(R.string.settings_reset_all_confirm),
        confirmLabel = stringResource(R.string.settings_reset_all_confirm_button),
        onConfirm = {
            onClose()
            onReset()
        },
        onDismissRequest = onClose
    )
}

/** A section heading in the drawer; one style for every section. */
@Composable
private fun DrawerSectionTitle(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.labelLarge,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
        modifier = Modifier.padding(horizontal = 4.dp)
    )
}

@Composable
private fun ShellItem(
    modifier: Modifier = Modifier,
    icon: ImageVector,
    label: String,
    selected: Boolean,
    destructive: Boolean = false,
    onClick: () -> Unit
) {
    val style = LocalDrawerVisualStyle.current
    val shape = when (style) {
        DrawerVisualStyle.COMPACT -> neonShape(9.dp)
        DrawerVisualStyle.GLASS -> neonShape(22.dp)
        DrawerVisualStyle.CONSOLE -> neonShape(6.dp)
        DrawerVisualStyle.CLASSIC -> neonShape(18.dp)
    }
    val interactionSource = remember { MutableInteractionSource() }
    val isFocused by interactionSource.collectIsFocusedAsState()
    val border = if (isFocused) {
        BorderStroke(2.dp, MaterialTheme.colorScheme.primary.copy(alpha = 0.95f))
    } else {
        BorderStroke(1.dp, MaterialTheme.colorScheme.onSurface.copy(alpha = 0.05f))
    }
    Surface(
        modifier = modifier
            .fillMaxWidth()
            .activateDrawerItemOnGamepad(onClick)
            .clickable(
                interactionSource = interactionSource,
                indication = null,
                onClick = onClick
            )
            .focusable(interactionSource = interactionSource),
        shape = shape,
        color = when {
            selected && style == DrawerVisualStyle.CONSOLE -> MaterialTheme.colorScheme.primaryContainer
            selected -> MaterialTheme.colorScheme.primary.copy(alpha = if (style == DrawerVisualStyle.GLASS) 0.22f else 0.16f)
            style == DrawerVisualStyle.COMPACT -> MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.06f)
            style == DrawerVisualStyle.GLASS -> MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.26f)
            style == DrawerVisualStyle.CONSOLE -> MaterialTheme.colorScheme.surfaceContainerHigh
            else -> MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.18f)
        },
        border = border
    ) {
        Row(
            modifier = Modifier
                .clip(shape)
                .padding(
                    horizontal = if (style == DrawerVisualStyle.COMPACT) 12.dp else 16.dp,
                    vertical = when (style) {
                        DrawerVisualStyle.COMPACT -> 10.dp
                        DrawerVisualStyle.CONSOLE -> 16.dp
                        else -> 12.dp
                    }
                ),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Icon(
                imageVector = icon,
                contentDescription = null,
                tint = when {
                    destructive -> MaterialTheme.colorScheme.error
                    selected -> MaterialTheme.colorScheme.primary
                    else -> MaterialTheme.colorScheme.onSurfaceVariant
                },
                modifier = Modifier.size(if (style == DrawerVisualStyle.CONSOLE) 22.dp else 20.dp)
            )
            Text(
                text = label,
                style = when (style) {
                    DrawerVisualStyle.COMPACT -> MaterialTheme.typography.labelLarge
                    DrawerVisualStyle.CONSOLE -> MaterialTheme.typography.titleMedium
                    else -> MaterialTheme.typography.titleSmall
                },
                color = when {
                    destructive -> MaterialTheme.colorScheme.error
                    selected -> MaterialTheme.colorScheme.primary
                    else -> MaterialTheme.colorScheme.onSurface
                },
                maxLines = 2,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier
                    .weight(1f)
                    .padding(start = 12.dp)
            )
        }
    }
}

private fun Modifier.activateDrawerItemOnGamepad(onClick: () -> Unit): Modifier {
    return onPreviewKeyEvent { keyEvent ->
        val nativeEvent = keyEvent.nativeKeyEvent
        if (nativeEvent.action != AndroidKeyEvent.ACTION_DOWN || nativeEvent.repeatCount != 0) {
            return@onPreviewKeyEvent false
        }
        when (nativeEvent.keyCode) {
            AndroidKeyEvent.KEYCODE_BUTTON_A,
            AndroidKeyEvent.KEYCODE_BUTTON_1,
            AndroidKeyEvent.KEYCODE_DPAD_CENTER,
            AndroidKeyEvent.KEYCODE_ENTER,
            AndroidKeyEvent.KEYCODE_NUMPAD_ENTER -> {
                onClick()
                true
            }
            else -> false
        }
    }
}

/** Brings a focused row into view [margin] px clear of the edge, instead of flush against it. */
@OptIn(ExperimentalFoundationApi::class)
private class MarginBringIntoViewSpec(private val margin: Float) : BringIntoViewSpec {
    override fun calculateScrollDistance(offset: Float, size: Float, containerSize: Float): Float {
        val start = offset - margin
        val end = offset + size + margin
        return when {
            start >= 0f && end <= containerSize -> 0f
            // Taller than the window with its margins: line up its top.
            end - start > containerSize -> start
            start < 0f -> start
            else -> end - containerSize
        }
    }
}
