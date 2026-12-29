// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.settings

import com.sbro.emucorev.core.MotionKind
import com.sbro.emucorev.core.AppMotion
import com.sbro.emucorev.ui.common.TitleWithHelp
import com.sbro.emucorev.ui.common.tvFocusFrame
import com.sbro.emucorev.data.store.StoreMotions
import com.sbro.emucorev.data.store.StoreKind
import com.sbro.emucorev.ui.common.tvFocusGroup
import com.sbro.emucorev.ui.common.tvChosen
import com.sbro.emucorev.ui.common.focusFrame
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.selection.selectable
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.AutoAwesome
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.R
import com.sbro.emucorev.data.ControlPreferences
import com.sbro.emucorev.data.GameMenuMotionSpec
import com.sbro.emucorev.data.GameMenuMotions
import com.sbro.emucorev.ui.common.FadingLazyRow
import com.sbro.emucorev.ui.emulation.enterTransition
import com.sbro.emucorev.ui.emulation.exitTransition
import com.sbro.emucorev.ui.emulation.gameMenuSideIsRight
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.style.Surface
import kotlinx.coroutines.delay

private val MotionNames = listOf(
    GameMenuMotions.SLIDE to R.string.game_menu_motion_slide,
    GameMenuMotions.FADE to R.string.game_menu_motion_fade,
    GameMenuMotions.ZOOM to R.string.game_menu_motion_zoom,
    GameMenuMotions.RISE to R.string.game_menu_motion_rise,
    GameMenuMotions.DROP to R.string.game_menu_motion_drop,
    GameMenuMotions.SPRING to R.string.game_menu_motion_spring,
    GameMenuMotions.INSTANT to R.string.game_menu_motion_instant
)

/** Settings -> Customization -> Game menu: how the menu opens and closes, each choice in its own miniature. */
@Composable
internal fun GameMenuMotionPicker(horizontalPadding: Dp = 16.dp) {
    val context = LocalContext.current
    val preferences = remember(context) { ControlPreferences(context) }
    val choice by preferences.gameMenuMotionChoice.collectAsState(initial = preferences.gameMenuMotionChoiceValue)
    val applied by preferences.gameMenuMotion.collectAsState(initial = preferences.gameMenuMotionValue)
    val storeId = GameMenuMotions.storeId(choice)
    val hubMotions = rememberHubChoices(StoreKind.MOTION) { app, id -> StoreMotions.load(app, id) }
    val chooseHubMotion = rememberHubChooser()

    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        TitleWithHelp(
            text = stringResource(R.string.game_menu_motion),
            helpText = stringResource(R.string.game_menu_motion_help),
            resetTip = false,
            style = MaterialTheme.typography.titleSmall,
            fontWeight = FontWeight.SemiBold,
            modifier = Modifier.padding(horizontal = horizontalPadding)
                .settingsJumpAnchor(stringResource(R.string.game_menu_motion))
        )
        Text(
            text = stringResource(R.string.game_menu_motion_help),
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.padding(horizontal = horizontalPadding)
        )
        FadingLazyRow(
            modifier = Modifier.fillMaxWidth().tvFocusGroup(),
            contentPadding = PaddingValues(horizontal = horizontalPadding),
            horizontalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            // In use from a backup, but its package is not installed here.
            if (storeId != null && !hubMotions.isInUse(storeId)) {
                item {
                    MotionPreview(spec = applied, label = stringResource(R.string.game_menu_store_item), selected = true, onClick = {})
                }
            }
            // No keys: with them the row would stay at the first built-in choice and hide the Hub ones before it.
            items(hubMotions.orEmpty()) { motion ->
                MotionPreview(spec = motion.content, label = motion.name, selected = motion.id == storeId, onClick = { chooseHubMotion(motion) })
            }
            items(MotionNames) { (key, label) ->
                MotionPreview(
                    spec = GameMenuMotions.resolve(key, null),
                    label = stringResource(label),
                    selected = storeId == null && key == choice,
                    onClick = { preferences.setGameMenuMotionBuiltIn(key) }
                )
            }
        }
    }
}

/**
 * A miniature game screen. The menu panel of the chosen one keeps opening and closing with [spec], the others stand
 * open: all of them at once would only distract.
 */
@Composable
private fun MotionPreview(spec: GameMenuMotionSpec, label: String, selected: Boolean, onClick: () -> Unit) {
    val scheme = MaterialTheme.colorScheme
    val shape = neonShape(16.dp)
    var open by remember { mutableStateOf(true) }
    LaunchedEffect(spec, selected) {
        while (selected) {
            open = false
            delay(500 + (400 * AppMotion.total(MotionKind.GAME_MENU)).toLong())
            open = true
            delay(1500 + (500 * AppMotion.total(MotionKind.GAME_MENU)).toLong())
        }
        open = true
    }
    Column(
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(6.dp)
    ) {
        MotionMiniature(spec = spec, open = open, selected = selected, onClick = onClick)
        Text(
            text = label,
            style = MaterialTheme.typography.labelMedium,
            color = if (selected) scheme.primary else scheme.onSurfaceVariant,
            fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
            textAlign = TextAlign.Center,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier.width(112.dp)
        )
    }
}

@Composable
private fun MotionMiniature(spec: GameMenuMotionSpec, open: Boolean, selected: Boolean, onClick: () -> Unit) {
    val scheme = MaterialTheme.colorScheme
    val shape = neonShape(16.dp)
        Surface(
            modifier = Modifier
                .size(width = 112.dp, height = 72.dp)
                .tvChosen(selected)
                .focusFrame(shape, outlined = selected)
                .tvFocusFrame(shape, outlined = selected)
                .selectable(selected = selected, role = Role.RadioButton, onClick = onClick),
            shape = shape,
            color = Color.Transparent,
            border = BorderStroke(
                if (selected) 2.dp else 1.dp,
                if (selected) scheme.primary else scheme.outlineVariant.copy(alpha = 0.6f)
            )
        ) {
            Box(
                modifier = Modifier
                    .clip(shape)
                    .background(Brush.linearGradient(listOf(Color(0xFF1B2433), Color(0xFF0B0E14), Color(0xFF1E1A2B)))),
                contentAlignment = Alignment.CenterEnd
            ) {
                AnimatedVisibility(
                    visible = open,
                    enter = spec.enterTransition(gameMenuSideIsRight()),
                    exit = spec.exitTransition(gameMenuSideIsRight()),
                    modifier = Modifier.fillMaxHeight()
                ) {
                    Column(
                        modifier = Modifier
                            .fillMaxHeight()
                            .width(46.dp)
                            .background(scheme.surface.copy(alpha = 0.94f))
                            .padding(6.dp),
                        verticalArrangement = Arrangement.spacedBy(4.dp)
                    ) {
                        repeat(4) { index ->
                            Box(
                                Modifier
                                    .fillMaxWidth(if (index == 0) 1f else 0.8f)
                                    .height(7.dp)
                                    .clip(neonShape(3.dp))
                                    .background(if (index == 0) scheme.primary else scheme.onSurface.copy(alpha = 0.22f))
                            )
                        }
                    }
                }
            }
        }
}

/** Shown only while the applied theme has an animated background: lets the user keep it still. */
@Composable
internal fun LiveThemeBackgroundsToggle() {
    if (com.sbro.emucorev.ui.theme.LocalThemeExtras.current.liveBackground == null) return
    val context = LocalContext.current
    val preferences = remember(context) { com.sbro.emucorev.data.AppPreferences(context) }
    val enabled by preferences.liveThemeBackgroundsFlow.collectAsState(initial = preferences.liveThemeBackgrounds)
    SettingToggleRow(
        title = stringResource(R.string.settings_live_theme_background),
        description = withHelp(stringResource(R.string.settings_live_theme_background_desc), stringResource(R.string.settings_live_theme_background_help)),
        checked = enabled,
        onCheckedChange = { preferences.liveThemeBackgrounds = it },
        onResetDefault = { preferences.liveThemeBackgrounds = true },
        icon = Icons.Rounded.AutoAwesome
    )
}
