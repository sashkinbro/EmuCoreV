// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.common

import com.sbro.emucorev.core.motionPageFling
import com.sbro.emucorev.core.MotionKind
import com.sbro.emucorev.core.AppMotion
import com.sbro.emucorev.ui.theme.style.PassingChip
import com.sbro.emucorev.ui.theme.neon.neonChipShape
import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.FastOutLinearInEasing
import androidx.compose.animation.core.FastOutSlowInEasing
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.LinearOutSlowInEasing
import androidx.compose.animation.core.tween
import androidx.compose.foundation.MutatePriority
import androidx.compose.foundation.gestures.BringIntoViewSpec
import androidx.compose.foundation.gestures.LocalBringIntoViewSpec
import androidx.compose.foundation.gestures.animateScrollBy
import androidx.compose.foundation.focusGroup
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.interaction.DragInteraction
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyListScope
import androidx.compose.foundation.lazy.LazyListState
import androidx.compose.foundation.pager.HorizontalPager
import androidx.compose.foundation.pager.PagerState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.Stable
import androidx.compose.runtime.derivedStateOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.Saver
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.runtime.snapshots.Snapshot
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.focus.FocusDirection
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.graphics.ClipOp
import androidx.compose.ui.graphics.drawscope.clipRect
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.input.pointer.PointerEventPass
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.Layout
import androidx.compose.ui.layout.layout
import androidx.compose.ui.layout.layoutId
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.unit.Constraints
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.platform.LocalSoftwareKeyboardController
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import androidx.compose.ui.util.lerp
import com.sbro.emucorev.ui.theme.ScreenHorizontalPadding
import com.sbro.emucorev.ui.theme.style.FilterChip
import kotlin.math.abs
import kotlin.math.floor
import kotlin.math.roundToInt
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.drop
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch

/*
 * Tabs whose pages are swiped. The pager's position is the only record of which tab is open: the page, the
 * highlight in the strip and the strip's own scrolling are all worked out from it, so they cannot drift apart
 * and nothing can be left standing between two tabs.
 */

/** Where the highlight of the strip is, in the strip's own pixels. */
internal class TabMark(val left: Float, val width: Float)

/** The places of the tabs' buttons in the strip. */
internal class TabBounds(val left: FloatArray, val width: FloatArray) {
    override fun equals(other: Any?) = other is TabBounds && left.contentEquals(other.left) && width.contentEquals(other.width)
    override fun hashCode() = left.contentHashCode() * 31 + width.contentHashCode()
}

/** The way to a tab that is not next to the open one: the pages between are not shown. */
private class FarJump(val index: Int, val forward: Boolean, val mark: TabMark?, val alpha: Float) {
    /** 0..1, even in time; the page leaves in the first half and the new one comes in the second. */
    var time by mutableFloatStateOf(0f)
    var arrived by mutableStateOf(false)
}

@Stable
internal class PagedTabsState<T : Any>(tabs: List<T>, open: T, scroll: IntArray? = null) {
    var tabs by mutableStateOf(tabs)
        private set

    val pager = PagerState(currentPage = tabs.indexOf(open).coerceAtLeast(0)) { this.tabs.size }

    private val lists = HashMap<T, LazyListState>()
    private var jump by mutableStateOf<FarJump?>(null)
    private var moving: Job? = null

    internal var bounds by mutableStateOf<TabBounds?>(null)

    /** Whether a finger is on the pages. */
    internal var touched by mutableStateOf(false)

    /** Whether nothing has moved for a while, and which page is being made ahead: one at a time. */
    internal var idle by mutableStateOf(false)
    internal var filling by mutableIntStateOf(NONE)

    internal fun list(): LazyListState = list(at(pager.currentPage))

    init {
        if (scroll != null) lists[open] = LazyListState(scroll[0], scroll[1])
    }

    /** The tab that takes most of the screen, or the one on its way there: for titles. */
    val current: T by derivedStateOf { at(jump?.index ?: pager.currentPage) }

    /** The tab that is open once nothing moves: for everything that happens because a tab was opened. */
    val settled: T by derivedStateOf { at(pager.settledPage) }

    /** Where all this is going; a second press of a shoulder button counts from here. */
    val aimedAt: T get() = at(jump?.index ?: pager.targetPage)

    val inMotion: Boolean by derivedStateOf { jump != null || abs(pager.currentPageOffsetFraction) > AT_REST }

    private fun at(index: Int): T = tabs[index.coerceIn(tabs.indices)]

    fun list(tab: T): LazyListState = lists.getOrPut(tab) { LazyListState() }

    /** A tab opens at its top; the one that is open keeps its place. */
    fun rewindOthers(open: T) = lists.forEach { (tab, list) -> if (tab != open) list.requestScrollToItem(0) }

    /** Opens [tab] at once. */
    fun snapTo(tab: T) {
        val index = tabs.indexOf(tab)
        if (index < 0) return
        moving?.cancel()
        jump = null
        pager.requestScrollToPage(index)
    }

    /** Another set of tabs: the open one stays open, or the first one opens if it is gone. */
    fun update(newTabs: List<T>) {
        if (newTabs == tabs) return
        val open = aimedAt
        moving?.cancel()
        jump = null
        tabs = newTabs
        pager.requestScrollToPage(newTabs.indexOf(open).coerceAtLeast(0))
    }

    /** Goes to [tab] on the screen: slides to a neighbour, and passes over the pages before a far one. */
    fun goTo(tab: T, scope: CoroutineScope) {
        val index = tabs.indexOf(tab)
        if (index < 0 || (tab == aimedAt && (jump != null || pager.targetPage == index && inMotion))) return
        val position = pager.currentPage + pager.currentPageOffsetFraction
        val distance = index - position
        if (jump == null && abs(distance) < AT_REST) return
        val before = moving
        if (jump == null && abs(distance) <= 1f + AT_REST) {
            moving = scope.launch {
                before?.cancelAndJoin()
                pager.animateScrollToPage(index, animationSpec = tween(AppMotion.millis(MotionKind.PAGES, SLIDE_MS), easing = FastOutSlowInEasing))
            }
            return
        }
        // Taken before the old way ends, so that the new one goes on from what is on the screen.
        val next = FarJump(index, forward = distance > 0, mark = bounds?.let(::mark), alpha = pageAlpha())
        jump = next
        moving = scope.launch {
            before?.cancelAndJoin()
            var there = false
            try {
                pager.scroll(MutatePriority.PreventUserInput) {
                    val clock = Animatable(0f)
                    clock.animateTo(1f, tween(AppMotion.millis(MotionKind.PAGES, JUMP_MS), easing = LinearEasing)) {
                        next.time = value
                        if (!there && value >= 0.5f) {
                            there = true
                            with(pager) { updateCurrentPage(index) }
                            next.arrived = true
                        }
                    }
                }
            } finally {
                if (jump === next) {
                    if (!there) pager.requestScrollToPage(index)
                    jump = null
                }
            }
        }
    }

    /** The highlight for the present position; its two ends move between those of the tabs. */
    fun mark(bounds: TabBounds): TabMark {
        val last = bounds.left.lastIndex
        val way = jump
        if (way != null) {
            val to = way.index.coerceIn(0, last)
            val from = way.mark ?: return TabMark(bounds.left[to], bounds.width[to])
            val part = FastOutSlowInEasing.transform(way.time)
            return TabMark(lerp(from.left, bounds.left[to], part), lerp(from.width, bounds.width[to], part))
        }
        val position = (pager.currentPage + pager.currentPageOffsetFraction).coerceIn(0f, last.toFloat())
        val from = floor(position).toInt()
        val to = (from + 1).coerceAtMost(last)
        val part = position - from
        return TabMark(lerp(bounds.left[from], bounds.left[to], part), lerp(bounds.width[from], bounds.width[to], part))
    }

    /** How far this movement has come, in tabs or in parts of a far jump; only its change matters. */
    internal fun progress(): Float = jump?.time ?: (pager.currentPage + pager.currentPageOffsetFraction)

    private fun pageAlpha(): Float {
        val way = jump ?: return 1f
        return if (way.arrived) LinearOutSlowInEasing.transform(way.time * 2 - 1f)
        else way.alpha * (1f - FastOutLinearInEasing.transform((way.time * 2).coerceAtMost(1f)))
    }

    /** What a far jump does to the pages. */
    fun Modifier.farJump(rtl: Boolean): Modifier = graphicsLayer {
        val way = jump ?: return@graphicsLayer
        val shown = pageAlpha()
        alpha = shown
        val side = if (way.forward != rtl) 1f else -1f
        translationX = (1f - shown) * size.width * JUMP_SHIFT * if (way.arrived) side else -side
    }
}

/** Keeps the pages from ever standing between two tabs, whatever has interrupted the movement. */
@Composable
private fun SettlePages(state: PagedTabsState<*>) {
    LaunchedEffect(state) {
        val pager = state.pager
        snapshotFlow {
            !state.touched && !pager.isScrollInProgress && abs(pager.currentPageOffsetFraction) > AT_REST
        }.collectLatest { stranded ->
            while (stranded) {
                delay(STRANDED_MS)
                try {
                    pager.animateScrollToPage(pager.currentPage)
                    break
                } catch (e: CancellationException) {
                    // Another movement took over; if this effect itself is over, delay() ends it.
                }
            }
        }
    }
}

/** Tabs under a bar that scrolls away. What is open and where it stood outlives a turn of the screen. */
@Stable
internal class TabbedScreenState<T : Enum<T>>(tabs: List<T>, open: T, scroll: IntArray? = null, barGone: Float = 0f) {
    val tabs = PagedTabsState(tabs, open, scroll)
    val bar = CollapsingHeaderState(barGone)
}

@Composable
internal fun <T : Enum<T>> rememberTabbedScreen(tabs: List<T>, open: T = tabs.first()): TabbedScreenState<T> {
    val saver = remember(tabs) {
        Saver<TabbedScreenState<T>, ArrayList<Any>>(
            save = { state ->
                val tab = state.tabs.aimedAt
                val list = state.tabs.list(tab)
                arrayListOf(tab.name, list.firstVisibleItemIndex, list.firstVisibleItemScrollOffset, state.bar.gone)
            },
            restore = { saved ->
                val tab = tabs.firstOrNull { it.name == saved[0] }
                if (tab == null) null else TabbedScreenState(tabs, tab, intArrayOf(saved[1] as Int, saved[2] as Int), saved[3] as Float)
            }
        )
    }
    return rememberSaveable(saver = saver) { TabbedScreenState(tabs, open) }
}

/** The pages of [state]: swiped, turned by [PagedTabsState.goTo], never left between two tabs. */
@Composable
internal fun <T : Any> SwipedPages(
    state: PagedTabsState<T>,
    swipe: Boolean = true,
    page: @Composable (tab: T, modifier: Modifier) -> Unit
) {
    val rtl = LocalLayoutDirection.current == LayoutDirection.Rtl
    val focusManager = LocalFocusManager.current
    val keyboard = LocalSoftwareKeyboardController.current
    SettlePages(state)
    WatchIdle(state)
    LaunchedEffect(state) {
        // A text field on the page being left would pull the page back to itself.
        state.pager.interactionSource.interactions.collect {
            if (it is DragInteraction.Start) {
                keyboard?.hide()
                focusManager.clearFocus()
            }
        }
    }
    HorizontalPager(
        state = state.pager,
        modifier = with(state) { Modifier.fillMaxSize().watchTouch(state).farJump(rtl) },
        key = { state.tabs[it].toString() },
        beyondViewportPageCount = if (swipe) 1 else 0,
        userScrollEnabled = swipe,
        flingBehavior = motionPageFling(state.pager),
        verticalAlignment = Alignment.Top
    ) { index ->
        val tab = state.tabs.getOrNull(index) ?: return@HorizontalPager
        val filling = remember(state, index) { PageFilling(state, index) }
        LaunchedEffect(filling) { filling.fill() }
        if (remember(filling) { derivedStateOf { filling.part > 0f } }.value) {
            CompositionLocalProvider(LocalOnSwipedPage provides swipe) { page(tab, filling.modifier) }
        }
    }
}

/** The list of one page. With keys the page is turned by the shoulder buttons, not by running out of a row. */
@Composable
internal fun SwipedPageList(
    list: LazyListState,
    modifier: Modifier = Modifier,
    contentPadding: PaddingValues = PaddingValues(0.dp),
    verticalArrangement: Arrangement.Vertical = Arrangement.Top,
    content: LazyListScope.() -> Unit
) {
    FadingLazyColumn(
        state = list,
        contentPadding = contentPadding,
        verticalArrangement = verticalArrangement,
        modifier = modifier
            .fillMaxSize()
            .focusProperties {
                onExit = {
                    if (requestedFocusDirection == FocusDirection.Left || requestedFocusDirection == FocusDirection.Right) {
                        cancelFocusChange()
                    }
                }
            }
            .focusGroup(),
        content = content
    )
}

/** Notes a finger on the pages, for [SettlePages]. */
private fun Modifier.watchTouch(state: PagedTabsState<*>): Modifier = pointerInput(state) {
    try {
        awaitEachGesture {
            awaitFirstDown(requireUnconsumed = false, pass = PointerEventPass.Initial)
            state.touched = true
            do {
                val event = awaitPointerEvent(PointerEventPass.Final)
            } while (event.changes.any { it.pressed })
            state.touched = false
        }
    } finally {
        state.touched = false
    }
}

/**
 * How much of a page has been made, from its top. The pages beside the open one are made ahead, a little with every
 * frame and only while nothing moves, so that a swipe has them at once and making them is never felt. One that comes
 * on the screen before that is made in a few frames rather than in one long one.
 */
@Stable
private class PageFilling(private val state: PagedTabsState<*>, private val index: Int) {
    var part by mutableFloatStateOf(if (Snapshot.withoutReadObservation { onScreen() && !state.inMotion }) 1f else 0f)
        private set

    private fun onScreen(): Boolean {
        val pager = state.pager
        return abs(pager.currentPage + pager.currentPageOffsetFraction - index) < 1f - AT_REST
    }

    suspend fun fill() {
        try {
            while (part < 1f) {
                snapshotFlow { onScreen() || (state.idle && (state.filling == NONE || state.filling == index)) }.first { it }
                withFrameNanos { }
                val shown = onScreen()
                if (!shown) state.filling = index
                part = (part + if (shown) 0.25f else 0.08f).coerceAtMost(1f)
            }
        } finally {
            if (state.filling == index) state.filling = NONE
        }
    }

    val modifier = Modifier.layout { measurable, constraints ->
        val height = if (part >= 1f) constraints.maxHeight else (constraints.maxHeight * part).roundToInt()
        val placeable = measurable.measure(constraints.copy(minHeight = height, maxHeight = height))
        layout(placeable.width, constraints.maxHeight) { placeable.place(0, 0) }
    }
}

/** Notes when nothing has moved for a while. */
@Composable
private fun WatchIdle(state: PagedTabsState<*>) {
    LaunchedEffect(state) {
        snapshotFlow {
            state.touched || state.inMotion || state.pager.isScrollInProgress || state.list().isScrollInProgress
        }.collectLatest { busy ->
            state.idle = false
            if (!busy) {
                delay(IDLE_AFTER_MS)
                state.idle = true
            }
        }
    }
}

/**
 * The strip of tabs over swiped pages. At rest it is a plain row of chips; while the pages move, one highlight
 * travels between the chips with them, and the text under it changes colour exactly at its edge.
 */
@Composable
internal fun <T : Any> PagedTabStrip(
    state: PagedTabsState<T>,
    onSelected: (T) -> Unit,
    label: @Composable (T) -> String,
    icon: ((T) -> ImageVector)?,
    selectedTabFocusRequester: FocusRequester,
    modifier: Modifier = Modifier,
    horizontalContentPadding: Dp = ScreenHorizontalPadding,
    /** For names of any length, as those of games: a longer one is cut. */
    maxLabelWidth: Dp = Dp.Unspecified
) {
    val scroll = rememberScrollState()
    val rtl = LocalLayoutDirection.current == LayoutDirection.Rtl
    val tabs = state.tabs
    val open = state.current
    val moving = state.inMotion

    /** Where the strip has to be scrolled for the highlight to be in its middle. */
    fun middle(bounds: TabBounds): Float {
        val mark = state.mark(bounds)
        val centre = mark.left + mark.width / 2
        val fromStart = if (rtl) scroll.maxValue + scroll.viewportSize - centre else centre
        return (fromStart - scroll.viewportSize / 2f).coerceIn(0f, scroll.maxValue.toFloat())
    }

    LaunchedEffect(state, rtl) {
        // Follows the highlight; what the user had scrolled the strip by goes away along the first tab.
        var away = 0f
        var start = 0f
        var following = false
        snapshotFlow {
            val bounds = state.bounds
            if (bounds == null || !state.inMotion) null else middle(bounds) to state.progress()
        }.collect { now ->
            if (now == null || scroll.isScrollInProgress) {
                following = false
                return@collect
            }
            val (target, progress) = now
            if (!following) {
                following = true
                start = progress
                away = scroll.value - target
            }
            val left = 1f - abs(progress - start).coerceAtMost(1f)
            scroll.dispatchRawDelta(target + away * left - scroll.value)
        }
    }
    // Also when the strip gets another width, as with the device turned.
    LaunchedEffect(state, state.settled, state.bounds, moving, scroll.viewportSize, scroll.maxValue) {
        val bounds = state.bounds
        if (bounds == null || moving) return@LaunchedEffect
        val rest = middle(bounds) - scroll.value
        if (abs(rest) > 1f) scroll.animateScrollBy(rest)
    }

    // The travelling highlight is needed only once something moves: the strip appears without it.
    var travelReady by remember { mutableStateOf(false) }
    LaunchedEffect(Unit) {
        repeat(3) { withFrameNanos { } }
        travelReady = true
    }

    var focused by remember { mutableStateOf(false) }
    // The strip follows the highlight then; the chip that takes the focus must not pull it elsewhere.
    val ownBringIntoView = LocalBringIntoViewSpec.current
    val bringIntoView = remember(state, ownBringIntoView) {
        object : BringIntoViewSpec {
            override fun calculateScrollDistance(offset: Float, size: Float, containerSize: Float): Float =
                if (state.inMotion) 0f else ownBringIntoView.calculateScrollDistance(offset, size, containerSize)
        }
    }

    LaunchedEffect(state) {
        // Its focus goes on to the tab that opens, while the pages still move and only the highlight shows it.
        snapshotFlow { state.current }.drop(1).collect {
            withFrameNanos { }
            if (focused) { val _ = runCatching { selectedTabFocusRequester.requestFocus() } }
        }
    }

    val colors = premiumFilterChipColors()
    val shape = neonChipShape()
    CompositionLocalProvider(LocalBringIntoViewSpec provides bringIntoView) { Layout(
        modifier = modifier
            .fillMaxWidth()
            .onFocusChanged { focused = it.hasFocus }
            .scrollEdgeFade(
                fadeStart = { if (rtl) scroll.canScrollForward else scroll.canScrollBackward },
                fadeEnd = { if (rtl) scroll.canScrollBackward else scroll.canScrollForward }
            )
            .horizontalScroll(scroll),
        content = {
            if (travelReady || moving) {
                FilterChip(
                    selected = true,
                    onClick = {},
                    label = {},
                    shape = shape,
                    colors = colors,
                    modifier = Modifier.layoutId(MARK).focusProperties { canFocus = false }.clearAndSetSemantics { }
                )
                tabs.forEachIndexed { index, tab ->
                    PassingChip(
                        shape = shape,
                        label = { TabLabel(label(tab), maxLabelWidth) },
                        leadingIcon = icon?.let { { TabIcon(it(tab)) } },
                        modifier = Modifier
                            .layoutId(PASSING)
                            .focusProperties { canFocus = false }
                            .clearAndSetSemantics { }
                            .cutByMark(state, index, inside = true)
                    )
                }
            }
            tabs.forEachIndexed { index, tab ->
                FilterChip(
                    selected = tab == open && !moving,
                    onClick = { onSelected(tab) },
                    label = { TabLabel(label(tab), maxLabelWidth) },
                    leadingIcon = icon?.let { { TabIcon(it(tab)) } },
                    shape = shape,
                    colors = colors,
                    modifier = Modifier
                        .layoutId(CHIP)
                        .then(if (tab == open) Modifier.focusRequester(selectedTabFocusRequester) else Modifier)
                        .cutByMark(state, index, inside = false)
                )
            }
        }
    ) { measurables, constraints ->
        val gap = 8.dp.roundToPx()
        val side = horizontalContentPadding.roundToPx()
        val loose = Constraints(maxHeight = constraints.maxHeight)
        val chips = measurables.filter { it.layoutId == CHIP }.map { it.measure(loose) }
        val height = chips.maxOfOrNull { it.height } ?: 0
        // Tabs that all fit start at the edge too, like the rest of the page.
        val width = (chips.sumOf { it.width } + gap * (chips.size - 1).coerceAtLeast(0) + side * 2)
            .coerceAtLeast(constraints.minWidth)
        val left = IntArray(chips.size)
        var x = side
        for (i in chips.indices) {
            left[i] = if (rtl) width - x - chips[i].width else x
            x += chips[i].width + gap
        }
        val bounds = TabBounds(
            FloatArray(chips.size) { left[it].toFloat() },
            FloatArray(chips.size) { chips[it].width.toFloat() }
        )
        if (state.bounds != bounds) state.bounds = bounds
        fun fixed(width: Int) = Constraints(minWidth = width, maxWidth = width, maxHeight = height)
        val mark = if (moving && chips.isNotEmpty()) state.mark(bounds) else null
        val markChip = measurables.firstOrNull { it.layoutId == MARK }?.measure(
            fixed((mark?.width ?: chips.firstOrNull()?.width?.toFloat() ?: 0f).roundToInt())
        )
        val passing = measurables.filter { it.layoutId == PASSING }
            .mapIndexed { i, chip -> chip.measure(fixed(chips[i].width)) }
        layout(width, height) {
            // The chips stay on top for the finger, though all that shows under the highlight is below them.
            if (mark != null) {
                markChip?.place(mark.left.roundToInt(), (height - markChip.height) / 2)
                passing.forEachIndexed { i, chip -> chip.place(left[i], (height - chip.height) / 2) }
            }
            chips.forEachIndexed { i, chip -> chip.place(left[i], (height - chip.height) / 2) }
        }
    } }
}

@Composable
private fun TabLabel(text: String, maxWidth: Dp) =
    Text(text, Modifier.widthIn(max = maxWidth), style = MaterialTheme.typography.labelLarge, maxLines = 1, overflow = TextOverflow.Ellipsis)

@Composable
private fun TabIcon(icon: ImageVector) = Icon(icon, contentDescription = null, modifier = Modifier.size(16.dp))

/** While the highlight travels, draws only what is [inside] it, or only what is not. */
private fun Modifier.cutByMark(state: PagedTabsState<*>, index: Int, inside: Boolean): Modifier = drawWithContent {
    val bounds = state.bounds
    if (!state.inMotion || bounds == null || index > bounds.left.lastIndex) {
        if (!inside) drawContent()
        return@drawWithContent
    }
    val mark = state.mark(bounds)
    val left = mark.left - bounds.left[index]
    val right = left + mark.width
    if (right <= 0f || left >= size.width) {
        if (!inside) drawContent()
        return@drawWithContent
    }
    clipRect(left, -size.height, right, size.height * 2, if (inside) ClipOp.Intersect else ClipOp.Difference) {
        this@drawWithContent.drawContent()
    }
}

private const val MARK = "mark"
private const val PASSING = "passing"
private const val CHIP = "chip"

private const val AT_REST = 0.0005f
private const val SLIDE_MS = 300
private const val JUMP_MS = 320
private const val JUMP_SHIFT = 0.22f
private const val STRANDED_MS = 90L
private const val IDLE_AFTER_MS = 250L
private const val NONE = -1
