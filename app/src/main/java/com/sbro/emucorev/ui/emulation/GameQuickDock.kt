// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.emulation

import androidx.compose.material.icons.automirrored.rounded.MenuBook
import com.sbro.emucorev.ui.common.tvFocusFrame
import com.sbro.emucorev.ui.common.focusFrame
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.text.BasicText
import androidx.compose.foundation.text.TextAutoSize
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Gamepad
import androidx.compose.material.icons.rounded.Menu
import androidx.compose.material.icons.rounded.Pause
import androidx.compose.material.icons.rounded.PhotoCamera
import androidx.compose.material.icons.rounded.PlayArrow
import androidx.compose.material.icons.rounded.Restore
import androidx.compose.material.icons.rounded.Save
import androidx.compose.material.icons.rounded.SwapVert
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ripple
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.res.stringResource
import com.sbro.emucorev.R
import com.sbro.emucorev.data.QuickDockActionId
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.style.Surface
import com.sbro.emucorev.ui.theme.style.themePattern

/** One button of the quick-actions dock. */
internal data class QuickDockAction(
    val icon: ImageVector,
    val label: String,
    val enabled: Boolean = true,
    val active: Boolean = false,
    val onClick: () -> Unit
)

/**
 * The small panel that slides out of the edge handle on a tap: quick save, quick load, fast-forward,
 * screenshot and the full menu, one thumb-reach away without pausing the game.
 */
@Composable
internal fun GameQuickDock(actions: List<QuickDockAction>, onInteraction: () -> Unit) {
    val scheme = MaterialTheme.colorScheme
    Surface(
        modifier = Modifier.themePattern(neonShape(22.dp)),
        shape = neonShape(22.dp),
        color = scheme.surface.copy(alpha = 0.92f),
        border = BorderStroke(1.dp, scheme.outlineVariant.copy(alpha = 0.55f)),
        shadowElevation = 8.dp
    ) {
        Column(
            modifier = Modifier.padding(vertical = 8.dp, horizontal = 6.dp),
            verticalArrangement = Arrangement.spacedBy(2.dp),
            horizontalAlignment = Alignment.CenterHorizontally
        ) {
            actions.forEach { action -> QuickDockButton(action, onInteraction) }
        }
    }
}

/** Space kept between the dock and the top and bottom of the screen. */
internal val QuickDockScreenMargin = 8.dp

/** The icon of a dock button. */
internal fun quickDockIcon(id: QuickDockActionId, paused: Boolean = false): ImageVector = when (id) {
    QuickDockActionId.SAVE -> Icons.Rounded.Save
    QuickDockActionId.LOAD -> Icons.Rounded.Restore
    QuickDockActionId.SCREENSHOT -> Icons.Rounded.PhotoCamera
    QuickDockActionId.PAUSE -> if (paused) Icons.Rounded.PlayArrow else Icons.Rounded.Pause
    QuickDockActionId.CONTROLS -> Icons.Rounded.Gamepad
    QuickDockActionId.MENU -> Icons.Rounded.Menu
    QuickDockActionId.SWAP_SCREENS -> Icons.Rounded.SwapVert
    QuickDockActionId.GUIDE -> Icons.AutoMirrored.Rounded.MenuBook
}

/** The label of a dock button. */
@Composable
internal fun quickDockLabel(id: QuickDockActionId, paused: Boolean = false): String = when (id) {
    QuickDockActionId.SAVE -> stringResource(R.string.emulation_quick_save)
    QuickDockActionId.LOAD -> stringResource(R.string.emulation_quick_load)
    QuickDockActionId.SCREENSHOT -> stringResource(R.string.game_screenshot)
    QuickDockActionId.PAUSE -> stringResource(if (paused) R.string.emulation_resume else R.string.emulation_pause)
    QuickDockActionId.CONTROLS -> stringResource(R.string.game_dock_controls)
    QuickDockActionId.MENU -> stringResource(R.string.game_menu_title_short)
    QuickDockActionId.SWAP_SCREENS -> stringResource(R.string.dual_swap_screens)
    QuickDockActionId.GUIDE -> stringResource(R.string.guide_open)
}

@Composable
private fun QuickDockButton(action: QuickDockAction, onInteraction: () -> Unit) {
    val scheme = MaterialTheme.colorScheme
    val haptics = LocalHapticFeedback.current
    val interaction = remember { MutableInteractionSource() }
    Column(
        modifier = Modifier
            .width(72.dp)
            .clip(neonShape(14.dp))
            .focusFrame(neonShape(14.dp))
            .tvFocusFrame(neonShape(14.dp))
            .clickable(
                interactionSource = interaction,
                indication = ripple(),
                enabled = action.enabled,
                role = Role.Button,
                onClickLabel = action.label
            ) {
                onInteraction()
                haptics.performHapticFeedback(HapticFeedbackType.ContextClick)
                action.onClick()
            }
            .padding(vertical = 5.dp)
            .alpha(if (action.enabled) 1f else 0.38f),
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(3.dp)
    ) {
        Box(
            modifier = Modifier
                .size(38.dp)
                .clip(CircleShape)
                .background(if (action.active) scheme.primary else scheme.primary.copy(alpha = 0.14f)),
            contentAlignment = Alignment.Center
        ) {
            Icon(
                imageVector = action.icon,
                contentDescription = null,
                tint = if (action.active) scheme.onPrimary else scheme.primary,
                modifier = Modifier.size(21.dp)
            )
        }
        // Shrinks long translations instead of cutting them off.
        BasicText(
            text = action.label,
            style = MaterialTheme.typography.labelSmall.copy(
                color = if (action.active) scheme.primary else scheme.onSurface,
                textAlign = TextAlign.Center
            ),
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
            autoSize = TextAutoSize.StepBased(minFontSize = 8.sp, maxFontSize = 11.sp, stepSize = 0.5.sp)
        )
    }
}
