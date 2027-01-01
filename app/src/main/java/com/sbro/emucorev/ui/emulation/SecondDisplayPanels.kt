// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-3.0-or-later
package com.sbro.emucorev.ui.emulation

import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.BatteryManager
import android.os.Build
import android.text.format.DateFormat
import androidx.compose.animation.animateColorAsState
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.BatteryChargingFull
import androidx.compose.material.icons.rounded.BatteryStd
import androidx.compose.material.icons.rounded.Dashboard
import androidx.compose.material.icons.rounded.Gamepad
import androidx.compose.material.icons.rounded.Image
import androidx.compose.material.icons.rounded.Insights
import androidx.compose.material.icons.rounded.Save
import androidx.compose.material.icons.rounded.TouchApp
import androidx.compose.material3.Button
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.blur
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.input.pointer.PointerEventPass
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import coil3.compose.AsyncImage
import com.sbro.emucorev.R
import com.sbro.emucorev.core.vita.overlay.InputOverlay
import com.sbro.emucorev.data.CompanionDisplayMode
import com.sbro.emucorev.ui.common.fadingHorizontalScroll
import com.sbro.emucorev.ui.theme.neon.neonButtonShape
import com.sbro.emucorev.ui.theme.neon.neonShape
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import java.util.Date
import kotlin.math.max

/** One save-state slot as the second display shows it. */
internal data class CompanionSaveSlot(
    val slot: Int,
    val modified: Long,
    val previewPath: String?,
    /** The quick-save slot, which has a name instead of a number. */
    val quick: Boolean = false
)

/** Input and save callbacks the panels need besides [CompanionActions]. */
internal class CompanionInput(
    /** Right-stick deflection in -1..1; (0, 0) releases it. */
    val rightStick: (Float, Float) -> Unit,
    /** A pad button press or release (key codes as the touch overlay sends them). */
    val padKey: (Int, Boolean) -> Unit,
    val loadSlots: suspend () -> List<CompanionSaveSlot>,
    val selectSlot: (Int) -> Unit,
    /** Saves into or loads the current slot straight away; the panel asks before loading itself. */
    val save: (() -> Unit)?,
    val load: (() -> Unit)?,
    /** Changes whenever a save finishes, so the gallery reloads its pictures. */
    val slotsRevision: Long
)

/** The tabs on top of the second display, in order. */
internal val CompanionTabs = listOf(
    CompanionDisplayMode.Dashboard,
    CompanionDisplayMode.Gamepad,
    CompanionDisplayMode.Touchpad,
    CompanionDisplayMode.Saves,
    CompanionDisplayMode.Monitor,
    CompanionDisplayMode.Ambient
)

internal val CompanionDisplayMode.icon: ImageVector
    get() = when (this) {
        CompanionDisplayMode.Dashboard, CompanionDisplayMode.Info, CompanionDisplayMode.Off -> Icons.Rounded.Dashboard
        CompanionDisplayMode.Gamepad -> Icons.Rounded.Gamepad
        CompanionDisplayMode.Touchpad -> Icons.Rounded.TouchApp
        CompanionDisplayMode.Saves -> Icons.Rounded.Save
        CompanionDisplayMode.Monitor -> Icons.Rounded.Insights
        CompanionDisplayMode.Ambient -> Icons.Rounded.Image
    }

/** A compact strip of mode tabs; it scrolls with edge fades on narrow displays. */
@Composable
internal fun CompanionModeTabs(
    current: CompanionDisplayMode,
    label: @Composable (CompanionDisplayMode) -> String,
    onSelect: (CompanionDisplayMode) -> Unit,
    modifier: Modifier = Modifier
) {
    val scroll = rememberScrollState()
    Row(
        modifier = modifier.fadingHorizontalScroll(scroll).padding(horizontal = 8.dp),
        horizontalArrangement = Arrangement.spacedBy(6.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        for (mode in CompanionTabs) {
            val selected = mode == current || (mode == CompanionDisplayMode.Dashboard && current == CompanionDisplayMode.Info)
            val scheme = MaterialTheme.colorScheme
            val container by animateColorAsState(
                if (selected) scheme.primary else scheme.surfaceVariant.copy(alpha = 0.72f), label = "tab"
            )
            val content = if (selected) scheme.onPrimary else scheme.onSurfaceVariant
            Surface(
                onClick = { onSelect(mode) },
                shape = neonShape(999.dp),
                color = container,
                modifier = Modifier.height(34.dp)
            ) {
                Row(
                    Modifier.padding(horizontal = 12.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    Icon(mode.icon, contentDescription = null, tint = content, modifier = Modifier.size(18.dp))
                    Text(label(mode), color = content, style = MaterialTheme.typography.labelLarge, maxLines = 1)
                }
            }
        }
    }
}

/**
 * Dims [content] to near-black after [dimAfterSeconds] without a touch (0 = never). The first
 * touch on a dimmed display only wakes it, so a stray tap never presses anything.
 */
@Composable
internal fun CompanionDimmer(dimAfterSeconds: Int, content: @Composable () -> Unit) {
    var lastTouch by remember { mutableLongStateOf(System.currentTimeMillis()) }
    var dimmed by remember { mutableStateOf(false) }
    LaunchedEffect(dimAfterSeconds, lastTouch) {
        dimmed = false
        if (dimAfterSeconds <= 0) return@LaunchedEffect
        delay(dimAfterSeconds * 1000L)
        dimmed = true
    }
    val shade by animateFloatAsState(if (dimmed) 0.94f else 0f, tween(if (dimmed) 900 else 200), label = "dim")
    Box(
        Modifier.fillMaxSize().pointerInput(Unit) {
            awaitEachGesture {
                awaitFirstDown(requireUnconsumed = false, pass = PointerEventPass.Initial)
                lastTouch = System.currentTimeMillis()
            }
        }
    ) {
        content()
        if (shade > 0f) {
            Box(
                Modifier.fillMaxSize().background(Color.Black.copy(alpha = shade))
                    .then(if (dimmed) Modifier.pointerInput(Unit) { detectTapGestures { lastTouch = System.currentTimeMillis() } } else Modifier)
            )
        }
    }
}

/**
 * Touchpad: a drag turns the camera like the right stick, with the deflection following the
 * finger's speed and springing back when it stops.
 */
@Composable
internal fun CompanionTouchpad(
    input: CompanionInput,
    sensitivityPercent: Int,
    hint: String
) {
    val scope = rememberCoroutineScope()
    val density = LocalDensity.current
    val currentInput by rememberUpdatedState(input)
    val gain = sensitivityPercent / 100f
    var ring by remember { mutableStateOf(Offset.Unspecified) }
    val scheme = MaterialTheme.colorScheme
    Column(Modifier.fillMaxSize().padding(12.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
        Box(
            Modifier.weight(1f).fillMaxWidth()
                .clip(neonShape(24.dp))
                .background(scheme.surfaceVariant.copy(alpha = 0.55f))
                .border(1.dp, scheme.outline.copy(alpha = 0.35f), neonShape(24.dp))
                .pointerInput(gain) {
                    // Speed in dp per second that gives a full stick deflection at 100 %.
                    val fullSpeed = with(density) { 900.dp.toPx() }
                    awaitEachGesture {
                        val down = awaitFirstDown()
                        ring = down.position
                        var release: Job? = null
                        var lastTime = down.uptimeMillis
                        var last = down.position
                        while (true) {
                            val event = awaitPointerEvent()
                            val change = event.changes.firstOrNull { it.id == down.id } ?: break
                            if (!change.pressed) break
                            ring = change.position
                            val dt = max(8L, change.uptimeMillis - lastTime) / 1000f
                            val vx = (change.position.x - last.x) / dt
                            val vy = (change.position.y - last.y) / dt
                            currentInput.rightStick(
                                (vx / fullSpeed * gain).coerceIn(-1f, 1f),
                                (vy / fullSpeed * gain).coerceIn(-1f, 1f)
                            )
                            // A finger that stops moving lets the stick go back to centre.
                            release?.cancel()
                            release = scope.launch { delay(70); currentInput.rightStick(0f, 0f) }
                            lastTime = change.uptimeMillis
                            last = change.position
                            change.consume()
                        }
                        release?.cancel()
                        currentInput.rightStick(0f, 0f)
                        ring = Offset.Unspecified
                    }
                },
            contentAlignment = Alignment.Center
        ) {
            Text(
                hint,
                color = scheme.onSurfaceVariant.copy(alpha = 0.7f),
                style = MaterialTheme.typography.titleMedium,
                textAlign = TextAlign.Center,
                modifier = Modifier.padding(24.dp)
            )
            val primary = scheme.primary
            Canvas(Modifier.fillMaxSize()) {
                if (ring != Offset.Unspecified) {
                    drawCircle(primary.copy(alpha = 0.22f), radius = 46.dp.toPx(), center = ring)
                    drawCircle(primary, radius = 46.dp.toPx(), center = ring, style = Stroke(2.dp.toPx()))
                }
            }
        }
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            for ((key, name) in CompanionPadKeys) {
                CompanionHoldKey(name, Modifier.weight(1f)) { pressed -> currentInput.padKey(key, pressed) }
            }
        }
    }
}

/** Buttons a touchpad player still needs while their thumb is on the pad: the shoulders, Select and Start. */
private val CompanionPadKeys = listOf(
    InputOverlay.ControlId.l1 to "L", InputOverlay.ControlId.select to "SELECT",
    InputOverlay.ControlId.start to "START", InputOverlay.ControlId.r1 to "R"
)

@Composable
private fun CompanionHoldKey(label: String, modifier: Modifier, onPress: (Boolean) -> Unit) {
    var pressed by remember { mutableStateOf(false) }
    val scheme = MaterialTheme.colorScheme
    val color by animateColorAsState(if (pressed) scheme.primary else scheme.surfaceVariant, label = "key")
    Box(
        modifier.height(52.dp).clip(neonShape(16.dp)).background(color)
            .pointerInput(Unit) {
                detectTapGestures(onPress = {
                    pressed = true
                    onPress(true)
                    tryAwaitRelease()
                    pressed = false
                    onPress(false)
                })
            },
        contentAlignment = Alignment.Center
    ) {
        Text(
            label,
            color = if (pressed) scheme.onPrimary else scheme.onSurfaceVariant,
            fontWeight = FontWeight.Bold,
            style = MaterialTheme.typography.labelLarge
        )
    }
}

/** Save slots as picture cards: tap one to pick it, then save into it or load it. */
@Composable
internal fun CompanionSaves(
    input: CompanionInput,
    currentSlot: Int?
) {
    var slots by remember { mutableStateOf<List<CompanionSaveSlot>>(emptyList()) }
    var confirmLoad by remember { mutableStateOf(false) }
    LaunchedEffect(input.slotsRevision, currentSlot) {
        slots = runCatching { input.loadSlots() }.getOrDefault(emptyList())
    }
    LaunchedEffect(currentSlot) { confirmLoad = false }
    val context = LocalContext.current
    val scheme = MaterialTheme.colorScheme
    Column(Modifier.fillMaxSize().padding(horizontal = 12.dp, vertical = 8.dp)) {
        LazyVerticalGrid(
            columns = GridCells.Adaptive(150.dp),
            modifier = Modifier.weight(1f).fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
            contentPadding = PaddingValues(bottom = 8.dp)
        ) {
            items(slots, key = { it.slot }) { slot ->
                val selected = slot.slot == currentSlot
                Surface(
                    onClick = { input.selectSlot(slot.slot) },
                    shape = neonShape(16.dp),
                    color = scheme.surfaceVariant.copy(alpha = if (selected) 0.95f else 0.6f),
                    border = BorderStroke(if (selected) 2.dp else 1.dp, if (selected) scheme.primary else scheme.outline.copy(alpha = 0.3f))
                ) {
                    Column {
                        Box(
                            Modifier.fillMaxWidth().aspectRatio(16f / 9f).background(Color.Black.copy(alpha = 0.35f)),
                            contentAlignment = Alignment.Center
                        ) {
                            if (slot.previewPath != null) {
                                AsyncImage(
                                    model = slot.previewPath,
                                    contentDescription = null,
                                    contentScale = ContentScale.Crop,
                                    modifier = Modifier.fillMaxSize()
                                )
                            } else {
                                Text(
                                    stringResource(R.string.companion_slot_empty),
                                    color = scheme.onSurfaceVariant.copy(alpha = 0.6f),
                                    style = MaterialTheme.typography.labelMedium
                                )
                            }
                        }
                        Column(Modifier.padding(horizontal = 10.dp, vertical = 6.dp)) {
                            Text(
                                if (slot.quick) stringResource(R.string.emulation_savestate_quick_label) else stringResource(R.string.companion_slot_label, slot.slot),
                                style = MaterialTheme.typography.labelLarge,
                                fontWeight = FontWeight.Bold,
                                color = if (selected) scheme.primary else scheme.onSurface
                            )
                            Text(
                                if (slot.modified > 0L) formatSlotTime(context, slot.modified) else "—",
                                style = MaterialTheme.typography.labelSmall,
                                color = scheme.onSurfaceVariant,
                                maxLines = 1
                            )
                        }
                    }
                }
            }
        }
        val selectedSlot = slots.firstOrNull { it.slot == currentSlot }
        if (confirmLoad && input.load != null) {
            Row(
                Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalAlignment = Alignment.CenterVertically
            ) {
                Text(
                    stringResource(
                        R.string.companion_load_confirm,
                        if (selectedSlot?.quick == true) stringResource(R.string.emulation_savestate_quick_label)
                        else stringResource(R.string.companion_slot_label, currentSlot ?: 0)
                    ),
                    modifier = Modifier.weight(1f),
                    style = MaterialTheme.typography.bodyMedium,
                    color = scheme.onBackground
                )
                OutlinedButton(shape = neonButtonShape(), onClick = { confirmLoad = false }) { Text(stringResource(R.string.cancel)) }
                Button(shape = neonButtonShape(), onClick = { confirmLoad = false; input.load.invoke() }) { Text(stringResource(R.string.emulation_quickbar_quick_load)) }
            }
        } else {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Button(shape = neonButtonShape(), onClick = { input.save?.invoke() },
                    enabled = input.save != null,
                    modifier = Modifier.weight(1f)
                ) { Text(stringResource(R.string.emulation_quickbar_quick_save)) }
                OutlinedButton(shape = neonButtonShape(), onClick = { confirmLoad = true },
                    enabled = input.load != null && (selectedSlot?.modified ?: 0L) > 0L,
                    modifier = Modifier.weight(1f)
                ) { Text(stringResource(R.string.emulation_quickbar_quick_load)) }
            }
        }
    }
}

private fun formatSlotTime(context: Context, millis: Long): String {
    val date = Date(millis)
    return DateFormat.getMediumDateFormat(context).format(date) + "  " + DateFormat.getTimeFormat(context).format(date)
}

/** A rolling window of samples for the telemetry graph; pure logic, unit tested. */
internal class TelemetryRing(private val capacity: Int) {
    private val values = FloatArray(capacity)
    private var start = 0
    var size = 0
        private set

    fun add(value: Float) {
        if (size < capacity) {
            values[(start + size) % capacity] = value
            size++
        } else {
            values[start] = value
            start = (start + 1) % capacity
        }
    }

    operator fun get(index: Int): Float = values[(start + index) % capacity]

    fun max(): Float {
        var m = 0f
        for (i in 0 until size) m = maxOf(m, get(i))
        return m
    }

    fun average(): Float {
        if (size == 0) return 0f
        var sum = 0f
        for (i in 0 until size) sum += get(i)
        return sum / size
    }
}

internal data class BatteryInfo(val percent: Int, val charging: Boolean, val celsius: Float?)

internal fun readBattery(context: Context): BatteryInfo? {
    val intent = context.registerReceiver(null, IntentFilter(Intent.ACTION_BATTERY_CHANGED)) ?: return null
    val level = intent.getIntExtra(BatteryManager.EXTRA_LEVEL, -1)
    val scale = intent.getIntExtra(BatteryManager.EXTRA_SCALE, -1)
    if (level < 0 || scale <= 0 || !intent.getBooleanExtra(BatteryManager.EXTRA_PRESENT, true)) return null
    val status = intent.getIntExtra(BatteryManager.EXTRA_STATUS, -1)
    val temp = intent.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, Int.MIN_VALUE)
    return BatteryInfo(
        percent = level * 100 / scale,
        charging = status == BatteryManager.BATTERY_STATUS_CHARGING || status == BatteryManager.BATTERY_STATUS_FULL,
        celsius = temp.takeIf { it != Int.MIN_VALUE && it > 0 }?.let { it / 10f }
    )
}

/** The clock and battery, refreshed a few times a minute only. */
@Composable
private fun rememberClockAndBattery(): Pair<String, BatteryInfo?> {
    val context = LocalContext.current
    var clock by remember { mutableStateOf("") }
    var battery by remember { mutableStateOf<BatteryInfo?>(null) }
    LaunchedEffect(context) {
        val format = DateFormat.getTimeFormat(context)
        while (true) {
            clock = format.format(Date())
            battery = runCatching { readBattery(context) }.getOrNull()
            delay(5_000)
        }
    }
    return clock to battery
}

/** Live telemetry: an FPS graph over the last 30 s, speed, session time, clock, battery and heat. */
@Composable
internal fun CompanionMonitor(game: CompanionGame) {
    val ring = remember { TelemetryRing(120) }
    var revision by remember { mutableIntStateOf(0) }
    var latestFps by remember { mutableFloatStateOf(0f) }
    // The snapshot is formatted for the device locale, so "59,9" is as common as "59.9".
    val currentFps by rememberUpdatedState(game.fps?.replace(',', '.')?.toFloatOrNull() ?: 0f)
    // Four samples a second: cheap, and smooth enough for a 30 s window.
    LaunchedEffect(game.paused) {
        while (true) {
            if (!game.paused) {
                ring.add(currentFps)
                latestFps = currentFps
                revision++
            }
            delay(250)
        }
    }
    val (clock, battery) = rememberClockAndBattery()
    val scheme = MaterialTheme.colorScheme
    BoxWithConstraints(Modifier.fillMaxSize().padding(12.dp)) {
        val wide = maxWidth > maxHeight
        val tiles: @Composable (Modifier) -> Unit = { mod ->
            Column(mod, verticalArrangement = Arrangement.spacedBy(8.dp)) {
                // The core reports no speed percentage, so there is no speed tile rather than a dash.
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    MonitorTile("FPS", "%.1f".format(latestFps).let { own -> game.screenFps?.let { "\u2066$own → $it\u2069" } ?: own }, Modifier.weight(1f))
                    MonitorTile(stringResource(R.string.companion_monitor_session), game.timePlayed.substringAfterLast(' ').ifBlank { game.timePlayed }, Modifier.weight(1f))
                }
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    MonitorTile(stringResource(R.string.companion_monitor_clock), clock, Modifier.weight(1f))
                    MonitorTile(
                        stringResource(R.string.companion_monitor_battery),
                        battery?.let { "${it.percent}%" + if (it.charging) " ⚡" else "" } ?: "—",
                        Modifier.weight(1f)
                    )
                }
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    MonitorTile(
                        stringResource(R.string.companion_monitor_temperature),
                        battery?.celsius?.let { "%.0f°C".format(it) } ?: "—",
                        Modifier.weight(1f)
                    )
                }
            }
        }
        val graph: @Composable (Modifier) -> Unit = { mod ->
            Column(
                mod.clip(neonShape(18.dp)).background(scheme.surfaceVariant.copy(alpha = 0.55f)).padding(12.dp)
            ) {
                Text(
                    game.title,
                    style = MaterialTheme.typography.titleSmall,
                    color = scheme.onSurface,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                Spacer(Modifier.height(6.dp))
                val line = scheme.primary
                val grid = scheme.outline.copy(alpha = 0.25f)
                val avgColor = scheme.tertiary
                Canvas(Modifier.fillMaxWidth().weight(1f)) {
                    @Suppress("UNUSED_EXPRESSION") revision
                    val top = max(30f, (ring.max() / 30f).let { kotlin.math.ceil(it) } * 30f)
                    for (k in 1..3) {
                        val y = size.height * k / 4f
                        drawLine(grid, Offset(0f, y), Offset(size.width, y), 1.dp.toPx())
                    }
                    if (ring.size >= 2) {
                        val step = size.width / (ring.size - 1).coerceAtLeast(1)
                        val path = Path()
                        for (i in 0 until ring.size) {
                            val x = i * step
                            val y = size.height * (1f - (ring[i] / top).coerceIn(0f, 1f))
                            if (i == 0) path.moveTo(x, y) else path.lineTo(x, y)
                        }
                        val fill = Path().apply {
                            addPath(path)
                            lineTo((ring.size - 1) * step, size.height)
                            lineTo(0f, size.height)
                            close()
                        }
                        drawPath(fill, Brush.verticalGradient(listOf(line.copy(alpha = 0.35f), Color.Transparent)))
                        drawPath(path, line, style = Stroke(2.dp.toPx(), cap = StrokeCap.Round))
                        val avgY = size.height * (1f - (ring.average() / top).coerceIn(0f, 1f))
                        drawLine(avgColor.copy(alpha = 0.7f), Offset(0f, avgY), Offset(size.width, avgY), 1.dp.toPx())
                    }
                }
            }
        }
        if (wide) {
            Row(Modifier.fillMaxSize(), horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                graph(Modifier.weight(1.3f).fillMaxSize())
                tiles(Modifier.weight(1f))
            }
        } else {
            Column(Modifier.fillMaxSize(), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                graph(Modifier.weight(1f).fillMaxWidth())
                tiles(Modifier.fillMaxWidth())
            }
        }
    }
}

@Composable
private fun MonitorTile(label: String, value: String, modifier: Modifier) {
    val scheme = MaterialTheme.colorScheme
    Column(
        modifier.clip(neonShape(14.dp)).background(scheme.surfaceVariant.copy(alpha = 0.55f))
            .padding(horizontal = 12.dp, vertical = 8.dp)
    ) {
        Text(label, style = MaterialTheme.typography.labelSmall, color = scheme.onSurfaceVariant, maxLines = 1)
        Text(
            value,
            style = MaterialTheme.typography.titleLarge,
            fontWeight = FontWeight.Bold,
            color = scheme.onSurface,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis
        )
    }
}

/** A calm screen: the cover blurred into a backdrop, the cover itself, a big clock and the battery. */
@Composable
internal fun CompanionAmbient(game: CompanionGame) {
    val (clock, battery) = rememberClockAndBattery()
    Box(Modifier.fillMaxSize().background(Color.Black)) {
        if (!game.artwork.isNullOrBlank()) {
            AsyncImage(
                model = game.artwork,
                contentDescription = null,
                contentScale = ContentScale.Crop,
                modifier = Modifier.fillMaxSize()
                    .then(if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) Modifier.blur(36.dp) else Modifier)
                    .alpha(if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) 0.55f else 0.25f)
            )
        }
        Box(Modifier.fillMaxSize().background(Brush.verticalGradient(listOf(Color.Black.copy(alpha = 0.15f), Color.Black.copy(alpha = 0.7f)))))
        BoxWithConstraints(Modifier.fillMaxSize().padding(20.dp)) {
            val wide = maxWidth > maxHeight
            val cover: @Composable () -> Unit = {
                if (!game.artwork.isNullOrBlank()) {
                    AsyncImage(
                        model = game.artwork,
                        contentDescription = null,
                        contentScale = ContentScale.Fit,
                        modifier = Modifier.heightIn(max = if (wide) maxHeight * 0.8f else maxHeight * 0.42f)
                            .widthIn(max = if (wide) maxWidth * 0.36f else maxWidth * 0.7f)
                            .clip(neonShape(10.dp))
                    )
                }
            }
            val info: @Composable () -> Unit = {
                Column(horizontalAlignment = if (wide) Alignment.Start else Alignment.CenterHorizontally) {
                    Text(clock, color = Color.White, fontSize = 64.sp, fontWeight = FontWeight.Light)
                    Text(
                        game.title,
                        color = Color.White.copy(alpha = 0.92f),
                        style = MaterialTheme.typography.titleLarge,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                        textAlign = if (wide) TextAlign.Start else TextAlign.Center
                    )
                    Spacer(Modifier.height(6.dp))
                    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        battery?.let {
                            Icon(
                                if (it.charging) Icons.Rounded.BatteryChargingFull else Icons.Rounded.BatteryStd,
                                contentDescription = null,
                                tint = Color.White.copy(alpha = 0.8f),
                                modifier = Modifier.size(18.dp)
                            )
                            Text("${it.percent}%", color = Color.White.copy(alpha = 0.8f), style = MaterialTheme.typography.labelLarge)
                        }
                        Text(game.timePlayed, color = Color.White.copy(alpha = 0.8f), style = MaterialTheme.typography.labelLarge)
                    }
                }
            }
            if (wide) {
                Row(Modifier.fillMaxSize(), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(28.dp, Alignment.CenterHorizontally)) {
                    cover(); info()
                }
            } else {
                Column(Modifier.fillMaxSize(), horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(18.dp, Alignment.CenterVertically)) {
                    cover(); info()
                }
            }
        }
    }
}

/** Keeps the stick centred when the pad leaves the composition mid-drag. */
internal fun releaseCompanionInput(input: CompanionInput) {
    input.rightStick(0f, 0f)
    for ((key, _) in CompanionPadKeys) input.padKey(key, false)
}
