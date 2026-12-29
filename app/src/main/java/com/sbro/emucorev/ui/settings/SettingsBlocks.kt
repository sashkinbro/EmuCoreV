// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.settings

import androidx.annotation.StringRes
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyListScope
import androidx.compose.material3.LocalAbsoluteTonalElevation
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.LocalTonalElevationEnabled
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.contentColorFor
import androidx.compose.material3.surfaceColorAtElevation
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Outline
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathOperation
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.addOutline
import androidx.compose.ui.graphics.drawscope.clipRect
import androidx.compose.ui.layout.layout
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Constraints
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.sbro.emucorev.ui.common.SectionCard
import com.sbro.emucorev.ui.common.TitleWithHelp
import com.sbro.emucorev.ui.theme.ScreenHorizontalPadding
import com.sbro.emucorev.ui.theme.neon.LocalNeonTheme
import com.sbro.emucorev.ui.theme.neon.NeonRed
import com.sbro.emucorev.ui.theme.neon.NeonYellow
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.style.PanelLook
import com.sbro.emucorev.ui.theme.style.panelLook

/*
 * What a tab of the settings or of the game manager holds, as data: sections of rows and whole groups. On a swiped
 * page every row of a section is a list item of its own, so that only the rows on the screen exist and making the
 * page beside the open one costs little; a TV shows the same as whole cards in a column.
 *
 * A row draws its own piece of the card: the card is painted at its full shape and clipped to the row, so corners,
 * cut edges, the neon border and the tonal colour are the very pixels SectionCard draws, for every shape style.
 * A theme whose card changes with its height gets the whole card laid out behind every row, see DecoratedCardSlice.
 */

/** What a row is found by in the search: its name, and the other words on it (options, description, help). */
internal data class SearchTerms(@param:StringRes val title: Int, val words: List<Int>)

internal fun searchAs(@StringRes title: Int, @StringRes vararg words: Int) = SearchTerms(title, words.toList())

internal class SettingsRow(val key: String, val terms: List<SearchTerms>, val content: @Composable () -> Unit)

/** An option that is not on the tab now; a result for it leads to the row [shownBy], which turns it on. */
internal data class HiddenSetting(val shownBy: String, val terms: List<SearchTerms>)

internal sealed class SettingsBlock(val key: String) {
    /** A title over a card of [rows]; [name] is the title's string, for the search. */
    class Section(
        key: String,
        val title: String,
        val helpText: String?,
        val padding: Dp,
        @param:StringRes val name: Int,
        val rows: List<SettingsRow>,
        val hidden: List<HiddenSetting>
    ) : SettingsBlock(key)

    /**
     * Whatever is not a card of rows, or a card that is made by its own code; it may show nothing.
     * [name] is the card's title, for the search.
     */
    class Whole(
        key: String,
        val terms: List<SearchTerms>,
        @param:StringRes val name: Int,
        val content: @Composable () -> Unit
    ) : SettingsBlock(key)
}

internal class SettingsRows {
    val rows = ArrayList<SettingsRow>()
    val hidden = ArrayList<HiddenSetting>()

    /**
     * A row of the card; several things it shows keep the card's spacing between them. It has to show something,
     * so whether it exists is decided by the caller and never inside of it. [terms] are what the search finds it by.
     */
    fun row(key: String, vararg terms: SearchTerms, content: @Composable () -> Unit) {
        rows += SettingsRow(key, terms.toList(), content)
    }

    /** An option that is off; the search still finds it and leads to the row [shownBy] of this card. */
    fun hidden(shownBy: String, vararg terms: SearchTerms) {
        hidden += HiddenSetting(shownBy, terms.toList())
    }
}

internal class SettingsBlocks {
    val blocks = ArrayList<SettingsBlock>()

    fun section(
        key: String,
        title: String,
        helpText: String? = null,
        padding: Dp = SettingsSectionContentPadding,
        @StringRes name: Int = 0,
        rows: SettingsRows.() -> Unit
    ) {
        val built = SettingsRows().apply(rows)
        blocks += SettingsBlock.Section(key, title, helpText, padding, name, built.rows, built.hidden)
    }

    fun block(key: String, vararg terms: SearchTerms, @StringRes name: Int = 0, content: @Composable () -> Unit) {
        blocks += SettingsBlock.Whole(key, terms.toList(), name, content)
    }
}

internal fun settingsBlocks(build: SettingsBlocks.() -> Unit): List<SettingsBlock> = SettingsBlocks().apply(build).blocks

/** The blocks as whole cards, one under another in the column of the caller. */
@Composable
internal fun SettingsBlocksColumn(blocks: List<SettingsBlock>) {
    blocks.forEach { block ->
        androidx.compose.runtime.key(block.key) {
            when (block) {
                is SettingsBlock.Section -> SectionCard(
                    title = block.title,
                    helpText = block.helpText,
                    contentPadding = PaddingValues(block.padding)
                ) {
                    block.rows.forEach { row -> androidx.compose.runtime.key(row.key) { row.content() } }
                }
                is SettingsBlock.Whole -> block.content()
            }
        }
    }
}

/**
 * The blocks as list items, [gap] under each one that shows something. [rowHeights] has to outlive the list's
 * updates: it is what the rows of a card know of each other, see [CardPlace].
 */
internal fun LazyListScope.settingsBlocks(blocks: List<SettingsBlock>, rowHeights: MutableMap<String, Int>, gap: Dp) {
    blocks.forEach { block ->
        when (block) {
            is SettingsBlock.Whole -> item(key = block.key, contentType = "settings-block") {
                CompositionLocalProvider(LocalSettingsItemKey provides block.key) {
                    Column(
                        modifier = Modifier.fillMaxWidth().gapBelow(gap).settingsJumpRow(block.key),
                        verticalArrangement = Arrangement.spacedBy(gap)
                    ) { block.content() }
                }
            }
            is SettingsBlock.Section -> {
                val titleKey = block.key + SECTION_TITLE_KEY
                item(key = titleKey, contentType = "settings-section-title") {
                    CompositionLocalProvider(LocalSettingsItemKey provides titleKey) {
                        Box(Modifier.settingsJumpRow(titleKey)) { SettingsSectionTitle(block.title, block.helpText) }
                    }
                }
                val keys = block.rows.map { "${block.key}:${it.key}" }
                block.rows.forEachIndexed { index, row ->
                    val slice = CardSlice.of(index, block.rows.size)
                    item(key = keys[index], contentType = "settings-row") {
                        CompositionLocalProvider(LocalSettingsItemKey provides keys[index]) {
                            Box(Modifier.padding(bottom = if (slice.bottom) gap else 0.dp).settingsJumpRow(keys[index])) {
                                SettingsCardSlice(slice, block.padding, CardPlace(keys, index, rowHeights)) { row.content() }
                            }
                        }
                    }
                }
            }
        }
    }
}

/** Room below what takes some room itself, so that a block that shows nothing leaves no hole. */
private fun Modifier.gapBelow(gap: Dp): Modifier = layout { measurable, constraints ->
    val placeable = measurable.measure(constraints)
    val room = if (placeable.height > 0) gap.roundToPx() else 0
    layout(placeable.width, placeable.height + room) { placeable.place(0, 0) }
}

/** Where a row sits in its section's card. */
internal enum class CardSlice(val top: Boolean, val bottom: Boolean) {
    Whole(top = true, bottom = true),
    Top(top = true, bottom = false),
    Middle(top = false, bottom = false),
    Bottom(top = false, bottom = true);

    companion object {
        fun of(index: Int, count: Int): CardSlice = when {
            count == 1 -> Whole
            index == 0 -> Top
            index == count - 1 -> Bottom
            else -> Middle
        }
    }
}

/** A section's title, as [SectionCard] draws it, and the gap down to its card. */
@Composable
private fun SettingsSectionTitle(title: String, helpText: String?) {
    val neon = LocalNeonTheme.current
    Column(
        modifier = Modifier.fillMaxWidth().padding(bottom = SECTION_TITLE_GAP),
        verticalArrangement = Arrangement.spacedBy(SECTION_TITLE_GAP)
    ) {
        TitleWithHelp(
            text = if (neon) title.uppercase() else title,
            helpText = helpText,
            helpTitle = title,
            resetTip = false,
            style = MaterialTheme.typography.titleLarge.copy(
                fontWeight = FontWeight.SemiBold,
                letterSpacing = if (neon) 1.2.sp else MaterialTheme.typography.titleLarge.letterSpacing
            ),
            color = if (neon) NeonYellow else MaterialTheme.colorScheme.onBackground,
            modifier = Modifier.padding(horizontal = ScreenHorizontalPadding)
        )
        if (neon) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = ScreenHorizontalPadding)
                    .height(1.dp)
                    .background(Brush.horizontalGradient(listOf(NeonRed, NeonYellow, Color.Transparent)))
            ) {
                Box(modifier = Modifier.fillMaxWidth())
            }
        }
    }
}

/**
 * One row of a section's card. The card's [padding] goes to the first and last rows, the gap between rows to every
 * row but the last, so a column of slices is the card [SectionCard] draws.
 */
@Composable
private fun SettingsCardSlice(slice: CardSlice, padding: Dp, place: CardPlace, content: @Composable ColumnScope.() -> Unit) {
    val neon = LocalNeonTheme.current
    val shape = neonShape(24.dp)
    // The theme's own card (glass, bevel, pixel frame, ...), as the styled Surface asks for it.
    val look = panelLook(
        shape = shape,
        color = MaterialTheme.colorScheme.surface,
        border = if (neon) BorderStroke(1.dp, NeonYellow.copy(alpha = 0.14f)) else null,
        tonalElevation = CARD_TONAL_ELEVATION,
        shadowElevation = 0.dp
    )
    val elevation = LocalAbsoluteTonalElevation.current + look.tonalElevation
    // Surface leaves the tint off in light themes; this card is painted by hand, so it has to ask too.
    val color = if (look.color == MaterialTheme.colorScheme.surface && LocalTonalElevationEnabled.current) {
        MaterialTheme.colorScheme.surfaceColorAtElevation(elevation)
    } else {
        look.color
    }
    val border = look.border
    if (!look.sameAtAnyHeight()) {
        DecoratedCardSlice(slice, padding, place, shape, look, color, elevation, content)
        return
    }
    Box(
        modifier = Modifier
            .fillMaxWidth()
            .padding(horizontal = ScreenHorizontalPadding)
    ) {
        Box(Modifier.matchParentSize().clipToBounds().cardExtent(slice).background(color, shape))
        CompositionLocalProvider(
            LocalContentColor provides contentColorFor(MaterialTheme.colorScheme.surface),
            LocalAbsoluteTonalElevation provides elevation
        ) {
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .clip(if (slice == CardSlice.Whole) shape else SliceShape(shape, slice))
                    .padding(
                        start = padding,
                        end = padding,
                        top = if (slice.top) padding else 0.dp,
                        bottom = if (slice.bottom) padding else CARD_ROW_GAP
                    ),
                verticalArrangement = Arrangement.spacedBy(CARD_ROW_GAP),
                content = content
            )
        }
        if (border != null) {
            Box(Modifier.matchParentSize().clipToBounds().cardExtent(slice).border(border, shape))
        }
    }
}

/** A plain fill and outline: a row can draw its piece without knowing how tall the whole card is. */
private fun PanelLook.sameAtAnyHeight(): Boolean =
    modifier === Modifier && shadowElevation == 0.dp && (border == null || border.brush is SolidColor)

/**
 * A row of a card whose look depends on the card's full height (gradients, frames, shadows, punched edges).
 * The row's content sits inside the whole card, laid out at its full height; only the row's part is shown.
 */
@Composable
private fun DecoratedCardSlice(
    slice: CardSlice,
    padding: Dp,
    place: CardPlace,
    shape: Shape,
    look: PanelLook,
    color: Color,
    elevation: Dp,
    content: @Composable ColumnScope.() -> Unit
) {
    CompositionLocalProvider(
        LocalContentColor provides contentColorFor(MaterialTheme.colorScheme.surface),
        LocalAbsoluteTonalElevation provides elevation
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = ScreenHorizontalPadding)
                .onSizeChanged { place.record(it.height) }
                .cutAtOpenEdges(slice)
                .layout { measurable, constraints ->
                    val above = rowsAbove(slice, place)
                    val card = measurable.measure(constraints)
                    layout(card.width, card.height - above - rowsBelow(slice, place)) { card.place(0, -above) }
                }
                .then(look.modifier)
                .then(if (look.shadowElevation > 0.dp) Modifier.shadow(look.shadowElevation, shape, clip = false) else Modifier)
                .then(if (look.border == null) Modifier else Modifier.border(look.border, shape))
                .background(color, shape)
                .clip(shape)
                .layout { measurable, constraints ->
                    val above = rowsAbove(slice, place)
                    val row = measurable.measure(constraints)
                    layout(row.width, above + row.height + rowsBelow(slice, place)) { row.place(0, above) }
                }
                .padding(
                    start = padding,
                    end = padding,
                    top = if (slice.top) padding else 0.dp,
                    bottom = if (slice.bottom) padding else CARD_ROW_GAP
                ),
            verticalArrangement = Arrangement.spacedBy(CARD_ROW_GAP),
            content = content
        )
    }
}

private fun Density.rowsAbove(slice: CardSlice, place: CardPlace): Int =
    if (slice.top) 0 else place.above(UNSEEN_ROW_HEIGHT.roundToPx())

private fun Density.rowsBelow(slice: CardSlice, place: CardPlace): Int =
    if (slice.bottom) 0 else place.below(UNSEEN_ROW_HEIGHT.roundToPx())

/** Cuts the card where the next row goes on with it; its own edges stay free, for shadows drawn outside them. */
private fun Modifier.cutAtOpenEdges(slice: CardSlice): Modifier = drawWithContent {
    val free = size.width
    clipRect(
        left = -free,
        top = if (slice.top) -free else 0f,
        right = size.width + free,
        bottom = if (slice.bottom) size.height + free else size.height
    ) { this@drawWithContent.drawContent() }
}

/**
 * Where a row is in its card: the card's rows and the heights they had when last on screen. Rows not seen yet
 * count as an average one. All rows on screen use the same numbers, so the pieces of the card always meet.
 */
internal class CardPlace(private val rows: List<String>, private val index: Int, private val heights: MutableMap<String, Int>) {
    fun record(height: Int) {
        heights[rows[index]] = height
    }

    fun above(unseen: Int): Int = sum(0, index, unseen)

    fun below(unseen: Int): Int = sum(index + 1, rows.size, unseen)

    private fun sum(from: Int, to: Int, unseen: Int): Int {
        val seen = rows.mapNotNull { heights[it] }
        val average = if (seen.isEmpty()) unseen else seen.sum() / seen.size
        var sum = 0
        for (i in from until to) sum += heights[rows[i]] ?: average
        return sum
    }
}

/** Lays the card out taller than the row, past the edges it does not own, so only its own corners show. */
private fun Modifier.cardExtent(slice: CardSlice): Modifier = layout { measurable, constraints ->
    val width = constraints.maxWidth
    val height = constraints.maxHeight
    // Corners are at most half the width, so a width past each open edge hides them.
    val above = if (slice.top) 0 else width
    val below = if (slice.bottom) 0 else width
    val placeable = measurable.measure(Constraints.fixed(width, height + above + below))
    layout(width, height) { placeable.place(0, -above) }
}

/** The part of [card]'s outline that falls inside a slice, for clipping the row's content. */
private class SliceShape(private val card: Shape, private val slice: CardSlice) : Shape {
    override fun createOutline(size: Size, layoutDirection: LayoutDirection, density: Density): Outline {
        val above = if (slice.top) 0f else size.width
        val below = if (slice.bottom) 0f else size.width
        val full = Path().apply {
            addOutline(card.createOutline(Size(size.width, size.height + above + below), layoutDirection, density))
            translate(Offset(0f, -above))
        }
        val bounds = Path().apply { addRect(Rect(0f, 0f, size.width, size.height)) }
        return Outline.Generic(Path.combine(PathOperation.Intersect, full, bounds))
    }

    override fun equals(other: Any?) = other is SliceShape && other.card == card && other.slice == slice
    override fun hashCode() = card.hashCode() * 31 + slice.hashCode()
}

private val CARD_ROW_GAP = 12.dp
private val CARD_TONAL_ELEVATION = 2.dp

/** A row's height before any row of its card was on screen. */
private val UNSEEN_ROW_HEIGHT = 80.dp
private val SECTION_TITLE_GAP = 10.dp
