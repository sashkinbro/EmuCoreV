// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.emulation

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.BatteryChargingFull
import androidx.compose.material.icons.rounded.BatteryStd
import androidx.compose.material.icons.rounded.Memory
import androidx.compose.material.icons.rounded.Smartphone
import androidx.compose.material.icons.rounded.VideogameAsset
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.layout.Layout
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.clearAndSetSemantics
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.sbro.emucorev.R
import com.sbro.emucorev.ui.theme.neon.neonShape
import com.sbro.emucorev.ui.theme.style.Surface
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import java.io.File
import kotlin.math.abs
import kotlin.math.roundToInt

/** The processor's own sensors. Not every device lets an app read them; there what cannot be read is null. */
internal object ChipSensors {
    private val named: List<Pair<String, File>> by lazy {
        File("/sys/class/thermal").listFiles { file -> file.name.startsWith("thermal_zone") }.orEmpty()
            .mapNotNull { zone -> read(File(zone, "type"))?.let { it to File(zone, "temp") } }
    }
    private val cpuZones by lazy { named.filter { isCpu(it.first) }.map { it.second } }
    private val gpuZones by lazy { named.filter { isGpu(it.first) }.map { it.second } }
    private val batteryZones by lazy { named.filter { isBattery(it.first) }.map { it.second } }
    private val caseZones by lazy { caseSensors(named.map { it.first }).map { index -> named[index].second } }

    /** Once the case has shown a temperature of its own, it is not taken for a copy when they meet by chance. */
    @Volatile
    private var caseIsOwn = false

    fun cpu(): Int? = hottest(cpuZones)?.roundToInt()

    fun gpu(): Int? = hottest(gpuZones)?.roundToInt()

    /** What the hands feel. Null as well where the maker only repeats another sensor here, mostly the [battery]'s. */
    fun case(battery: Float?): Int? {
        val degrees = hottest(caseZones) ?: return null
        if (!caseIsOwn) {
            caseIsOwn = isOwn(degrees, listOf(battery, hottest(batteryZones), hottest(cpuZones), hottest(gpuZones)))
        }
        return degrees.roundToInt().takeIf { caseIsOwn }
    }

    /** Whether [degrees] are not what one of the [others] says. */
    internal fun isOwn(degrees: Float, others: List<Float?>): Boolean = others.all { it == null || abs(degrees - it) >= 1f }

    /** Where among [types] the sensors of the case are. Those of the board are not: they follow the processor. */
    internal fun caseSensors(types: List<String>): List<Int> = CASE.firstNotNullOfOrNull { kind ->
        types.indices.filter { kind.containsMatchIn(types[it]) }.takeIf(List<Int>::isNotEmpty)
    }.orEmpty()

    internal fun isCpu(type: String): Boolean = CPU.containsMatchIn(type) && "trip" !in type.lowercase()

    internal fun isGpu(type: String): Boolean = GPU.containsMatchIn(type)

    internal fun isBattery(type: String): Boolean = BATTERY.containsMatchIn(type)

    /** Degrees of what a sensor says: thousandths of a degree, tenths or whole ones, by the maker's taste. */
    internal fun degrees(raw: String?): Float? {
        val value = raw?.trim()?.toFloatOrNull() ?: return null
        val degrees = when {
            value >= 1_000f -> value / 1_000f
            value >= 200f -> value / 10f
            else -> value
        }
        return degrees.takeIf { it in 5f..125f }
    }

    private fun hottest(files: List<File>): Float? = files.mapNotNull { degrees(read(it)) }.maxOrNull()

    private fun read(file: File): String? = runCatching { file.readText().trim() }.getOrNull()?.takeIf(String::isNotEmpty)

    private val CPU = Regex("^(cpu|mtktscpu|ap[-_]?therm|big|mid|little|lit[-_]|prime|soc[-_]?therm|cluster)", RegexOption.IGNORE_CASE)
    private val GPU = Regex("^(gpu|mtktsgpu|g3d)", RegexOption.IGNORE_CASE)
    private val BATTERY = Regex("^(batt|bat[-_]|mtktsbattery)", RegexOption.IGNORE_CASE)
    private val CASE = listOf("^(shell|skin|case|surface|back)([-_]|$)", "^quiet[-_]therm")
        .map { Regex(it, RegexOption.IGNORE_CASE) }
}

private data class DeviceHealth(val battery: BatteryInfo?, val case: Int?, val cpu: Int?, val gpu: Int?)

/** The charge and the temperatures of the device, asked for only while this is on the screen, with the [time] played at the right. */
@Composable
internal fun DeviceHealthBadges(modifier: Modifier = Modifier, time: @Composable () -> Unit) {
    val context = LocalContext.current
    val health by produceState<DeviceHealth?>(null, context) {
        while (true) {
            value = withContext(Dispatchers.IO) {
                val battery = runCatching { readBattery(context) }.getOrNull()
                DeviceHealth(
                    battery,
                    ChipSensors.case(battery?.celsius), ChipSensors.cpu(), ChipSensors.gpu()
                )
            }
            delay(3_000)
        }
    }
    BadgeRows(modifier, time) {
        val now = health ?: return@BadgeRows
        val temperature = stringResource(R.string.companion_monitor_temperature)
        // One badge for the battery: four of them would take a second row on a phone.
        now.battery?.let { battery ->
            val degrees = battery.celsius?.roundToInt()
            val name = stringResource(R.string.companion_monitor_battery)
            HealthBadge(
                icon = if (battery.charging) Icons.Rounded.BatteryChargingFull else Icons.Rounded.BatteryStd,
                text = "${battery.percent}%" + degrees?.let { " · $it°" }.orEmpty(),
                description = "$name: ${battery.percent}%" + degrees?.let { ", $temperature: $it °C" }.orEmpty(),
                alarming = (battery.percent <= 15 && !battery.charging) || (degrees != null && degrees >= 45)
            )
        }
        now.case?.let {
            val name = stringResource(R.string.game_menu_case)
            HealthBadge(Icons.Rounded.Smartphone, "$name $it°", "$temperature, $name: $it °C", it >= 48)
        }
        now.cpu?.let { HealthBadge(Icons.Rounded.Memory, "CPU $it°", "$temperature, CPU: $it °C", it >= 90) }
        now.gpu?.let { HealthBadge(Icons.Rounded.VideogameAsset, "GPU $it°", "$temperature, GPU: $it °C", it >= 90) }
    }
}

/** How many badges go into each row: all in one, else the lower rows are the full ones, beside the time played. */
internal fun badgeRows(widths: List<Int>, gap: Int, room: Int): List<Int> {
    fun fits(part: List<Int>) = part.sum() + gap * (part.size - 1) <= room
    if (widths.isEmpty()) return emptyList()
    if (fits(widths)) return listOf(widths.size)
    // The battery and the case above, the processor and the graphics below.
    if (widths.size > 2 && fits(widths.dropLast(2)) && fits(widths.takeLast(2))) return listOf(widths.size - 2, 2)
    val rows = ArrayDeque<Int>()
    var end = widths.size
    while (end > 0) {
        var start = end - 1
        while (start > 0 && fits(widths.subList(start - 1, end))) start--
        rows.addFirst(end - start)
        end = start
    }
    return rows
}

/**
 * The rows of [badgeRows] and the one that the time played stands in: the last. Where the badges would pile up beside
 * it, it goes up to the first row, and the processor and the graphics get the last one for themselves.
 */
internal fun badgeRowsWithTime(widths: List<Int>, time: Int, gap: Int, room: Int): Pair<List<Int>, Int> {
    val beside = badgeRows(widths, gap, room - time - gap)
    if (beside.size > 2 && widths.size > 2) {
        val upper = widths.dropLast(2)
        val lower = widths.takeLast(2).sum() + gap
        if (upper.sum() + gap * upper.size + time <= room && lower <= room) return listOf(upper.size, 2) to 0
    }
    return beside to beside.lastIndex.coerceAtLeast(0)
}

@Composable
private fun BadgeRows(modifier: Modifier, time: @Composable () -> Unit, content: @Composable () -> Unit) {
    Layout(listOf(content, time), modifier) { (measurables, after), constraints ->
        val gap = 6.dp.roundToPx()
        val loose = constraints.copy(minWidth = 0, minHeight = 0)
        val badges = measurables.map { it.measure(loose) }
        val played = after.map { it.measure(loose) }
        val timeWidth = played.maxOfOrNull { it.width } ?: 0
        val (rows, timeRow) = badgeRowsWithTime(badges.map { it.width }, timeWidth, gap, constraints.maxWidth)
        val line = (badges + played).maxOfOrNull { it.height } ?: 0
        val lines = rows.size.coerceAtLeast(1)
        val height = line * lines + gap * (lines - 1)
        layout(constraints.maxWidth, height.coerceIn(constraints.minHeight, constraints.maxHeight)) {
            var next = 0
            rows.forEachIndexed { row, count ->
                var x = 0
                repeat(count) {
                    val badge = badges[next++]
                    badge.placeRelative(x, row * (line + gap) + (line - badge.height) / 2)
                    x += badge.width + gap
                }
            }
            played.forEach { it.placeRelative(constraints.maxWidth - it.width, timeRow * (line + gap) + (line - it.height) / 2) }
        }
    }
}

@Composable
private fun HealthBadge(icon: ImageVector, text: String, description: String, alarming: Boolean) {
    val scheme = MaterialTheme.colorScheme
    val accent = if (alarming) scheme.error else scheme.primary
    Surface(
        modifier = Modifier.clearAndSetSemantics { contentDescription = description },
        shape = neonShape(999.dp),
        color = scheme.surface.copy(alpha = 0.5f),
        border = BorderStroke(1.dp, accent.copy(alpha = if (alarming) 0.6f else 0.18f))
    ) {
        Row(
            modifier = Modifier.padding(start = 7.dp, end = 9.dp, top = 4.dp, bottom = 4.dp),
            horizontalArrangement = Arrangement.spacedBy(4.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Icon(icon, null, tint = accent, modifier = Modifier.size(14.dp))
            Text(
                text = text,
                style = MaterialTheme.typography.labelSmall.copy(fontWeight = FontWeight.SemiBold),
                color = if (alarming) scheme.error else scheme.onSurface,
                maxLines = 1,
                softWrap = false
            )
        }
    }
}
