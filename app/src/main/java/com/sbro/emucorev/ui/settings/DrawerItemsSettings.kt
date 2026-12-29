// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.settings

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.selection.toggleable
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Build
import androidx.compose.material.icons.rounded.Home
import androidx.compose.material.icons.rounded.KeyboardArrowDown
import androidx.compose.material.icons.rounded.KeyboardArrowUp
import androidx.compose.material.icons.rounded.Lock
import androidx.compose.material.icons.rounded.Settings
import androidx.compose.material.icons.rounded.SystemUpdateAlt
import androidx.compose.material.icons.rounded.VideoLibrary
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.key
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.R
import com.sbro.emucorev.core.CHEATS_ENABLED
import com.sbro.emucorev.core.LocalTvUiEnvironment
import com.sbro.emucorev.data.DrawerGroupId
import com.sbro.emucorev.data.DrawerItemId
import com.sbro.emucorev.navigation.LocalOpenHub
import com.sbro.emucorev.navigation.LocalOpenProjects
import com.sbro.emucorev.navigation.LocalOpenTranslations
import com.sbro.emucorev.navigation.LocalOpenVitaMode
import com.sbro.emucorev.navigation.drawerItemIcon
import com.sbro.emucorev.navigation.drawerItemLabel
import com.sbro.emucorev.navigation.title
import com.sbro.emucorev.ui.common.focusFrame
import com.sbro.emucorev.ui.theme.neon.neonShape

private val DrawerGroupId.icon: ImageVector
    get() = when (this) {
        DrawerGroupId.QUICK -> Icons.Rounded.Home
        DrawerGroupId.SETUP -> Icons.Rounded.SystemUpdateAlt
        DrawerGroupId.LIBRARY -> Icons.Rounded.VideoLibrary
        DrawerGroupId.TOOLS -> Icons.Rounded.Build
        DrawerGroupId.APP -> Icons.Rounded.Settings
    }

/** Which entries the side menu shows and in which order: for each of its parts a card that a press unfolds. */
@Composable
internal fun DrawerItemsEditor(
    hidden: Set<DrawerItemId>,
    order: List<DrawerItemId>,
    onVisibleChange: (DrawerItemId, Boolean) -> Unit,
    onSwap: (DrawerItemId, DrawerItemId) -> Unit
) {
    // What this build's menu never has is not offered.
    val absent = setOfNotNull(
        // No screen of the app gives the menu these two.
        DrawerItemId.INSTALL_FIRMWARE,
        DrawerItemId.REFRESH_LIBRARY,
        DrawerItemId.VITA_MODE.takeIf { LocalOpenVitaMode.current == null },
        DrawerItemId.HUB.takeIf { LocalOpenHub.current == null },
        DrawerItemId.TRANSLATIONS.takeIf { LocalOpenTranslations.current == null },
        DrawerItemId.PROJECTS.takeIf { LocalOpenProjects.current == null },
        DrawerItemId.CHEAT_MANAGER.takeIf { !CHEATS_ENABLED }
    )
    Column(
        modifier = Modifier.fillMaxWidth().padding(horizontal = 14.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        DrawerNote(stringResource(R.string.settings_customization_drawer_summary))
        DrawerGroupId.entries.forEach { group ->
            val items = group.ordered(order).filterNot(absent::contains)
            if (items.isEmpty()) return@forEach
            key(group) {
                FoldingListCard(
                    key = "drawer-${group.name}",
                    icon = group.icon,
                    title = stringResource(group.title),
                    summary = stringResource(R.string.game_dock_actions_count, items.count { it !in hidden }, items.size)
                ) {
                    items.forEachIndexed { index, item ->
                        key(item) {
                            DrawerItemEditorRow(
                                icon = drawerItemIcon(item),
                                title = drawerItemLabel(item),
                                visible = item.required || item !in hidden,
                                required = item.required,
                                canMoveUp = index > 0,
                                canMoveDown = index < items.lastIndex,
                                onVisibleChange = { onVisibleChange(item, it) },
                                onMove = { direction -> onSwap(item, items[index + direction]) }
                            )
                        }
                    }
                }
            }
        }
        DrawerNote(stringResource(R.string.settings_customization_drawer_required_note))
    }
}

@Composable
private fun DrawerNote(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant
    )
}

@Composable
private fun DrawerItemEditorRow(
    icon: ImageVector,
    title: String,
    visible: Boolean,
    required: Boolean,
    canMoveUp: Boolean,
    canMoveDown: Boolean,
    onVisibleChange: (Boolean) -> Unit,
    onMove: (Int) -> Unit
) {
    // With a remote the whole row is the switch.
    val tv = LocalTvUiEnvironment.current.enabled
    val rowSwitch = tv && !required
    val shape = neonShape(18.dp)
    Surface(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = 10.dp)
            .then(
                if (rowSwitch) {
                    Modifier.focusFrame(shape).toggleable(
                        value = visible,
                        interactionSource = null,
                        indication = null,
                        role = Role.Switch,
                        onValueChange = onVisibleChange
                    )
                } else {
                    Modifier
                }
            ),
        shape = shape,
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.32f)
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 12.dp, vertical = if (rowSwitch) 13.dp else 8.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Icon(icon, null, tint = MaterialTheme.colorScheme.primary, modifier = Modifier.size(22.dp))
            Text(title, modifier = Modifier.weight(1f).padding(start = 12.dp), style = MaterialTheme.typography.bodyLarge)
            if (!tv) {
                IconButton(onClick = { onMove(-1) }, enabled = canMoveUp) {
                    Icon(Icons.Rounded.KeyboardArrowUp, stringResource(R.string.settings_move_up))
                }
                IconButton(onClick = { onMove(1) }, enabled = canMoveDown) {
                    Icon(Icons.Rounded.KeyboardArrowDown, stringResource(R.string.settings_move_down))
                }
            }
            if (required) {
                Icon(
                    Icons.Rounded.Lock,
                    stringResource(R.string.settings_game_menu_required),
                    tint = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(12.dp).size(20.dp)
                )
            } else {
                Switch(checked = visible, onCheckedChange = onVisibleChange.takeUnless { rowSwitch })
            }
        }
    }
}
