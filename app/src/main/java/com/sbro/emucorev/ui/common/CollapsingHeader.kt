// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import androidx.compose.animation.core.animate
import androidx.compose.animation.core.tween
import androidx.compose.foundation.gestures.Orientation
import androidx.compose.foundation.gestures.ScrollableState
import androidx.compose.foundation.gestures.rememberScrollableState
import androidx.compose.foundation.gestures.scrollable
import androidx.compose.foundation.layout.Box
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.Stable
import androidx.compose.runtime.derivedStateOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.input.nestedscroll.NestedScrollConnection
import androidx.compose.ui.input.nestedscroll.NestedScrollSource
import androidx.compose.ui.input.nestedscroll.nestedScroll
import androidx.compose.ui.layout.Layout
import androidx.compose.ui.unit.Constraints
import kotlin.math.roundToInt

/** How much of the bar over a set of pages has gone up; every page's list moves the same bar. */
@Stable
internal class CollapsingHeaderState(gone: Float = 0f) : NestedScrollConnection {
    var gone by mutableFloatStateOf(gone)
        private set
    internal var height by mutableIntStateOf(Int.MAX_VALUE)

    /** The bar is away and what stays is at the top. */
    val pinned: Boolean by derivedStateOf { this.gone > 0f && this.gone >= height }

    /** The bar stays where it is, whatever is scrolled. */
    internal var kept = false

    fun show() {
        gone = 0f
    }

    internal suspend fun comeBack() {
        if (gone > 0f) animate(gone.coerceAtMost(height.toFloat()), 0f, animationSpec = tween(220)) { value, _ -> gone = value }
    }

    /** Moves the bar by a finger's [delta] and returns the part of it that was used. */
    internal fun move(delta: Float): Float {
        if (kept) return 0f
        val before = gone.coerceAtMost(height.toFloat())
        gone = (before - delta).coerceIn(0f, height.toFloat())
        return before - gone
    }

    override fun onPreScroll(available: Offset, source: NestedScrollSource): Offset =
        if (available.y < 0f) Offset(0f, move(available.y)) else Offset.Zero

    override fun onPostScroll(consumed: Offset, available: Offset, source: NestedScrollSource): Offset =
        if (available.y > 0f) Offset(0f, move(available.y)) else Offset.Zero
}

/**
 * A [bar] that scrolls away, a [strip] that stays, and [pages] below them which take all the room there is.
 * Dragging the bar or the strip moves [list], the list that is open. With [keepBar] the bar stays too.
 */
@Composable
internal fun CollapsingHeaderLayout(
    state: CollapsingHeaderState,
    list: () -> ScrollableState,
    bar: @Composable () -> Unit,
    strip: @Composable () -> Unit,
    pages: @Composable () -> Unit,
    modifier: Modifier = Modifier,
    keepBar: Boolean = false
) {
    LaunchedEffect(state, keepBar) {
        state.kept = keepBar
        if (keepBar) state.comeBack()
    }
    val openList = rememberUpdatedState(list)
    val byHeader = rememberScrollableState { delta ->
        val target = openList.value()
        if (delta < 0f) {
            val used = state.move(delta)
            used - target.dispatchRawDelta(used - delta)
        } else {
            val used = -target.dispatchRawDelta(-delta)
            used + state.move(delta - used)
        }
    }
    val drag = Modifier.scrollable(byHeader, Orientation.Vertical)
    Layout(
        modifier = modifier.clipToBounds(),
        content = {
            Box(Modifier.nestedScroll(state)) { pages() }
            Box(drag) { bar() }
            Box(drag) { strip() }
        }
    ) { (pagesPart, barPart, stripPart), constraints ->
        val loose = constraints.copy(minWidth = 0, minHeight = 0)
        // The bar may be taller than the screen, as with a card on its side: then it is dragged through.
        val barBox = barPart.measure(loose.copy(maxHeight = Constraints.Infinity))
        val stripBox = stripPart.measure(loose)
        if (state.height != barBox.height) state.height = barBox.height
        val top = barBox.height - state.gone.coerceAtMost(barBox.height.toFloat()).roundToInt()
        val room = (constraints.maxHeight - top - stripBox.height).coerceAtLeast(0)
        val pagesBox = pagesPart.measure(constraints.copy(minHeight = room, maxHeight = room))
        layout(constraints.maxWidth, constraints.maxHeight) {
            pagesBox.place(0, top + stripBox.height)
            barBox.place(0, top - barBox.height)
            stripBox.place(0, top)
        }
    }
}
