// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.CheckCircle
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.layout.layout
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalWindowInfo
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Constraints
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.DpOffset
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.style.DropdownMenu
import com.sbro.emucorev.ui.theme.style.DropdownMenuItem

/** The one look of a menu that drops down from a button or a card. */
@Composable
internal fun AppMenu(
    expanded: Boolean,
    onDismissRequest: () -> Unit,
    offset: DpOffset = DpOffset(0.dp, 0.dp),
    minWidth: Dp = 248.dp,
    content: @Composable ColumnScope.() -> Unit
) {
    val maxHeight = with(LocalDensity.current) {
        (LocalWindowInfo.current.containerSize.height.toDp() - 24.dp).coerceAtLeast(240.dp)
    }
    DropdownMenu(
        expanded = expanded,
        onDismissRequest = onDismissRequest,
        offset = offset,
        modifier = Modifier
            .widthIn(min = minWidth, max = 310.dp)
            .heightIn(max = maxHeight)
            .withoutMenuPadding(),
        shape = neonShape(20.dp),
        containerColor = MaterialTheme.colorScheme.surface,
        tonalElevation = 0.dp,
        shadowElevation = 12.dp,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.7f))
    ) {
        Spacer(modifier = Modifier.height(8.dp))
        content()
        Spacer(modifier = Modifier.height(8.dp))
    }
}

/** A line of [AppMenu]; [danger] is for what deletes or resets. */
@Composable
internal fun AppMenuItem(
    text: String,
    onClick: () -> Unit,
    icon: ImageVector? = null,
    emphasized: Boolean = false,
    danger: Boolean = false,
    enabled: Boolean = true,
    selected: Boolean = false
) {
    val colors = MaterialTheme.colorScheme
    val contentAlpha = if (enabled) 1f else 0.38f
    DropdownMenuItem(
        text = {
            Text(
                text = text,
                style = MaterialTheme.typography.labelLarge.copy(
                    fontWeight = if (emphasized || selected) FontWeight.SemiBold else FontWeight.Medium
                ),
                color = when {
                    danger -> colors.error
                    emphasized -> colors.primary
                    else -> colors.onSurface
                }.copy(alpha = contentAlpha),
                maxLines = 2,
                overflow = TextOverflow.Ellipsis
            )
        },
        onClick = onClick,
        enabled = enabled,
        leadingIcon = icon?.let {
            {
                val box = when {
                    danger -> colors.error.copy(alpha = 0.13f)
                    emphasized -> colors.primaryContainer
                    else -> colors.surfaceVariant.copy(alpha = 0.68f)
                }
                Box(
                    modifier = Modifier
                        .size(34.dp)
                        .clip(neonShape(11.dp))
                        .background(box.copy(alpha = box.alpha * contentAlpha)),
                    contentAlignment = Alignment.Center
                ) {
                    Icon(
                        imageVector = it,
                        contentDescription = null,
                        modifier = Modifier.size(19.dp),
                        tint = when {
                            danger -> colors.error
                            emphasized -> colors.onPrimaryContainer
                            else -> colors.onSurfaceVariant
                        }.copy(alpha = contentAlpha)
                    )
                }
            }
        },
        trailingIcon = if (!selected) null else {
            {
                Icon(
                    imageVector = Icons.Rounded.CheckCircle,
                    contentDescription = null,
                    tint = colors.primary,
                    modifier = Modifier.size(18.dp)
                )
            }
        },
        contentPadding = PaddingValues(horizontal = 12.dp)
    )
}

@Composable
internal fun AppMenuDivider() {
    HorizontalDivider(
        modifier = Modifier.padding(horizontal = 14.dp, vertical = 5.dp),
        color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.62f)
    )
}

/**
 * Material's menu keeps 8dp above and below its scrolling part, which leaves empty strips there and cuts the
 * items early; here the items scroll through the whole height.
 */
private fun Modifier.withoutMenuPadding(): Modifier = layout { measurable, constraints ->
    val padding = MenuPadding.roundToPx()
    val room = if (constraints.hasBoundedHeight) constraints.maxHeight + padding * 2 else Constraints.Infinity
    val placeable = measurable.measure(constraints.copy(minHeight = 0, maxHeight = room))
    layout(placeable.width, (placeable.height - padding * 2).coerceAtLeast(0)) { placeable.place(0, -padding) }
}

private val MenuPadding = 8.dp
