// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.layout.RowScope
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Modifier
import androidx.compose.ui.layout.onPlaced
import androidx.compose.ui.layout.positionInParent
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.LayoutDirection
import com.sbro.emucorev.R
import com.sbro.emucorev.core.AspectRatio
import com.sbro.emucorev.ui.theme.neon.neonChipShape
import kotlin.math.roundToInt
import kotlinx.coroutines.flow.first

/**
 * The values of an option as badges: the same ones in the settings, in the game manager and in the in-game menu.
 * A row longer than the screen opens with the chosen badge in the middle; [scroll] is the scroll of that row.
 */
@Composable
internal fun <T> RowScope.Badges(
    options: List<Pair<T, String>>,
    selected: T,
    scroll: ScrollState,
    enabled: Boolean = true,
    onSelected: (T) -> Unit
) {
    val rtl = LocalLayoutDirection.current == LayoutDirection.Rtl
    var middle by remember(scroll) { mutableStateOf<Int?>(null) }
    LaunchedEffect(scroll, middle == null) {
        val at = middle ?: return@LaunchedEffect
        val viewport = snapshotFlow { scroll.viewportSize }.first { it > 0 }
        scroll.scrollTo(at - viewport / 2)
    }
    options.forEach { (value, label) ->
        val chosen = value == selected
        FilterChip(
            modifier = Modifier
                .tvChosen(chosen)
                .then(
                    if (!chosen || middle != null) Modifier
                    else Modifier.onPlaced { badge ->
                        val center = badge.positionInParent().x + badge.size.width / 2f
                        val row = badge.parentLayoutCoordinates?.size?.width ?: 0
                        if (middle == null) middle = (if (rtl) row - center else center).roundToInt()
                    }
                ),
            colors = premiumFilterChipColors(),
            shape = neonChipShape(),
            selected = chosen,
            enabled = enabled,
            onClick = { onSelected(value) },
            label = { Text(label) }
        )
    }
}

/** The proportions of the picture, as the badges name them. */
@Composable
internal fun aspectRatioBadges(): List<Pair<String, String>> = AspectRatio.entries.map { choice ->
    choice.key to when (choice) {
        AspectRatio.AUTO -> stringResource(R.string.settings_aspect_ratio_auto)
        AspectRatio.STRETCH -> stringResource(R.string.settings_aspect_ratio_stretch)
        else -> choice.key.replace('-', ':')
    }
}
