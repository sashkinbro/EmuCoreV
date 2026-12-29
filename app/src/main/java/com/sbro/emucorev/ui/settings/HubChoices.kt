// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team

package com.sbro.emucorev.ui.settings

import java.lang.ref.SoftReference
import java.util.concurrent.ConcurrentHashMap
import com.sbro.emucorev.ui.common.tvFocusGroup
import com.sbro.emucorev.ui.common.tvChosen
import android.content.Context
import android.widget.Toast
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import coil3.compose.AsyncImage
import com.sbro.emucorev.R
import com.sbro.emucorev.data.hub.HubLocaleResolver
import com.sbro.emucorev.data.store.StoreApplier
import com.sbro.emucorev.data.store.StoreApplyResult
import com.sbro.emucorev.data.store.StoreInstalls
import com.sbro.emucorev.data.store.StoreItem
import com.sbro.emucorev.data.store.StoreKind
import com.sbro.emucorev.data.store.StoreRepository
import com.sbro.emucorev.data.store.StoreWallpapers
import com.sbro.emucorev.ui.common.FadingLazyRow
import com.sbro.emucorev.ui.common.gamepadFocusableCard
import com.sbro.emucorev.ui.common.premiumFilterChipColors
import com.sbro.emucorev.ui.theme.neon.neonChipShape
import com.sbro.emucorev.ui.common.focusFrame
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.style.FilterChip
import com.sbro.emucorev.ui.theme.style.Surface
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

private val readChoices = ConcurrentHashMap<Any, SoftReference<List<HubChoice<*>>>>()

/** Something installed from the Hub, offered in a settings row next to the built-in choices. */
@Immutable
internal data class HubChoice<out T>(val id: String, val name: String, val item: StoreItem?, val content: T)

/**
 * The installed Hub items of [kind] that [load] can use, by name; null until they have been read. Follows
 * installing and removing. [load] runs off the main thread and returns null for an item that does not fit.
 * A row that comes back on the screen has what was read last at once.
 */
@Composable
internal fun <T : Any> rememberHubChoices(kind: StoreKind, load: (Context, String) -> T?): List<HubChoice<T>>? {
    val context = LocalContext.current.applicationContext
    val locale = HubLocaleResolver.current()
    val key = kind to locale
    @Suppress("UNCHECKED_CAST")
    val known = remember(key) { readChoices[key]?.get() as List<HubChoice<T>>? }
    val choices by produceState(initialValue = known, context, key) {
        withContext(Dispatchers.IO) {
            combine(StoreInstalls.getInstance(context).installed, StoreRepository.get(context).catalog, ::Pair)
                .collectLatest { (installed, catalog) ->
                    val items = catalog?.catalog?.items.orEmpty()
                    value = installed.values
                        .filter { it.kind == kind }
                        .mapNotNull { pack ->
                            val content = load(context, pack.id) ?: return@mapNotNull null
                            val item = items.firstOrNull { it.id == pack.id }
                            val name = item?.displayName(locale)
                                ?: pack.id.replace('-', ' ').replaceFirstChar { it.titlecase() }
                            HubChoice(pack.id, name, item, content)
                        }
                        .sortedBy { it.name.lowercase() }
                        .also { readChoices[key] = SoftReference(it) }
                }
        }
    }
    return choices
}

/** Whether [id] is one of the installed items. While they are being read it is taken for one. */
internal fun List<HubChoice<*>>?.isInUse(id: String?): Boolean = id != null && (this == null || any { it.id == id })

/** Puts a picked Hub item to use, or says why it cannot be; `onApplied` runs after it is in use. */
@Composable
internal fun rememberHubChooser(onApplied: () -> Unit = {}): (HubChoice<*>) -> Unit {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val applier = remember(context) { StoreApplier(context) }
    return { choice ->
        scope.launch {
            val problem = when (applier.applyChoice(choice.id, choice.item, choice.name)) {
                StoreApplyResult.APPLIED -> null
                StoreApplyResult.NEEDS_PRO -> R.string.store_pro_sheet_title
                StoreApplyResult.NOT_INSTALLED -> R.string.store_msg_not_installed
                StoreApplyResult.UNSUPPORTED -> R.string.hub_theme_requires_newer_app
                StoreApplyResult.FAILED -> R.string.store_msg_apply_failed
            }
            if (problem != null) Toast.makeText(context, problem, Toast.LENGTH_SHORT).show() else onApplied()
        }
    }
}

@Composable
internal fun HubChoiceChip(choice: HubChoice<*>, selected: Boolean, onClick: () -> Unit) {
    FilterChip(
        selected = selected,
        onClick = onClick,
        shape = neonChipShape(),
        colors = premiumFilterChipColors(),
        label = { Text(choice.name) }
    )
}

/** Customization -> home background: the installed Hub wallpapers. Nothing is shown without one. */
@Composable
internal fun HubWallpaperRow(backgroundPath: String?, contentPadding: PaddingValues, modifier: Modifier = Modifier) {
    val context = LocalContext.current
    val wallpapers = rememberHubChoices(StoreKind.WALLPAPER) { app, id -> StoreWallpapers.image(app, id) }
    if (wallpapers.isNullOrEmpty()) return
    val appliedId by produceState<String?>(null, wallpapers, backgroundPath) {
        value = StoreWallpapers.appliedId(context, backgroundPath)
    }
    val choose = rememberHubChooser()
    FadingLazyRow(
        modifier = modifier.fillMaxWidth().tvFocusGroup(),
        contentPadding = contentPadding,
        horizontalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        items(wallpapers) { wallpaper ->
            WallpaperCard(wallpaper.name, wallpaper.id == appliedId, wallpaper.content) { choose(wallpaper) }
        }
    }
}

@Composable
private fun WallpaperCard(label: String, selected: Boolean, picture: Any, onClick: () -> Unit) {
    val interactionSource = remember { MutableInteractionSource() }
    val shape = neonShape(14.dp)
    Surface(
        modifier = Modifier
            .width(156.dp)
            .aspectRatio(16f / 9f)
            .tvChosen(selected)
            .focusFrame(shape, outlined = selected)
            .clickable(interactionSource = interactionSource, indication = null, onClick = onClick)
            .gamepadFocusableCard(shape = shape, interactionSource = interactionSource, addFocusTarget = false),
        shape = shape,
        color = MaterialTheme.colorScheme.surfaceVariant,
        border = BorderStroke(
            if (selected) 2.dp else 1.dp,
            if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outlineVariant
        )
    ) {
        Box(modifier = Modifier.fillMaxSize()) {
            AsyncImage(model = picture, contentDescription = null, contentScale = ContentScale.Crop, modifier = Modifier.fillMaxSize())
            Box(
                Modifier
                    .fillMaxSize()
                    .background(Brush.verticalGradient(0.35f to Color.Transparent, 1f to Color.Black.copy(alpha = 0.82f)))
            )
            Text(
                text = label,
                modifier = Modifier.align(Alignment.BottomStart).padding(horizontal = 10.dp, vertical = 8.dp),
                style = MaterialTheme.typography.labelMedium.copy(fontWeight = FontWeight.Bold),
                color = Color.White,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis
            )
        }
    }
}
