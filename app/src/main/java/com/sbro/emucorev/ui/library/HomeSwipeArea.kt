// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.library

import androidx.compose.animation.core.Animatable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.awaitHorizontalTouchSlopOrCancellation
import androidx.compose.foundation.gestures.horizontalDrag
import androidx.compose.foundation.layout.Box
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.input.pointer.positionChange
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import kotlin.math.abs
import kotlinx.coroutines.launch

/**
 * The home screen with a place to either side of it. What moves sideways itself (the row of recent games) keeps its
 * swipes, and so does the side menu: with [drawer] a swipe away from the edge it lives behind is left to it.
 */
@Composable
internal fun HomeSwipeArea(onLeft: (() -> Unit)?, onRight: (() -> Unit)?, drawer: Boolean, content: @Composable () -> Unit) {
    val left by rememberUpdatedState(onLeft)
    val right by rememberUpdatedState(onRight)
    val rtl = LocalLayoutDirection.current == LayoutDirection.Rtl
    val scope = rememberCoroutineScope()
    val pulled = remember { Animatable(0f) }
    Box(
        Modifier
            .graphicsLayer { translationX = pulled.value * FOLLOWS }
            .pointerInput(drawer, rtl) {
                val edge = DRAWER_EDGE.toPx()
                val enough = ENOUGH.toPx()
                awaitEachGesture {
                    val down = awaitFirstDown(requireUnconsumed = false)
                    val fromDrawer = drawer && if (rtl) down.position.x > size.width - edge else down.position.x < edge
                    var way = 0f
                    val drag = awaitHorizontalTouchSlopOrCancellation(down.id) { change, over ->
                        val opensDrawer = fromDrawer && (over < 0f) == rtl
                        if (!opensDrawer && (if (over < 0f) left else right) != null) {
                            way = if (over < 0f) -1f else 1f
                            change.consume()
                        }
                    } ?: return@awaitEachGesture
                    var moved = drag.position.x - down.position.x
                    val lifted = horizontalDrag(drag.id) { change ->
                        moved += change.positionChange().x
                        change.consume()
                        // Not past where it began: there is nothing on that side of this swipe.
                        val shown = if (moved * way > 0f) moved else 0f
                        scope.launch { pulled.snapTo(shown) }
                    }
                    scope.launch { pulled.animateTo(0f) }
                    if (lifted && abs(moved) >= enough && moved * way > 0f) (if (way < 0f) left else right)?.invoke()
                }
            }
    ) { content() }
}

/** How much of the finger's way the screen goes along. */
private const val FOLLOWS = 0.25f
private val ENOUGH = 88.dp
internal val DRAWER_EDGE = 72.dp
