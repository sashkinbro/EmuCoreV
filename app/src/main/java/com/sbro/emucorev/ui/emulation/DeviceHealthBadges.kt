// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.emulation

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.BatteryChargingFull
import androidx.compose.material.icons.rounded.BatteryStd
import androidx.compose.material.icons.rounded.Memory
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
import kotlin.math.roundToInt

/** The processor's own sensors. Not every device lets an app read them; there what cannot be read is null. */
internal object ChipSensors {
    private val zones: Pair<List<File>, List<File>> by lazy {
        val named = File("/sys/class/thermal").listFiles { file -> file.name.startsWith("thermal_zone") }.orEmpty()
            .mapNotNull { zone -> read(File(zone, "type"))?.let { it to File(zone, "temp") } }
        named.filter { isCpu(it.first) }.map { it.second } to named.filter { isGpu(it.first) }.map { it.second }
    }

    fun cpu(): Int? = hottest(zones.first)

    fun gpu(): Int? = hottest(zones.second)

    internal fun isCpu(type: String): Boolean = CPU.containsMatchIn(type) && "trip" !in type.lowercase()

    internal fun isGpu(type: String): Boolean = GPU.containsMatchIn(type)

    /** Degrees of what a sensor says: thousandths of a degree, tenths or whole ones, by the maker's taste. */
    internal fun degrees(raw: String?): Int? {
        val value = raw?.trim()?.toFloatOrNull() ?: return null
        val degrees = when {
            value >= 1_000f -> value / 1_000f
            value >= 200f -> value / 10f
            else -> value
        }
        return degrees.takeIf { it in 5f..125f }?.roundToInt()
    }

    private fun hottest(files: List<File>): Int? = files.mapNotNull { degrees(read(it)) }.maxOrNull()

    private fun read(file: File): String? = runCatching { file.readText().trim() }.getOrNull()?.takeIf(String::isNotEmpty)

    private val CPU = Regex("^(cpu|mtktscpu|ap[-_]?therm|big|mid|little|lit[-_]|prime|soc[-_]?therm|cluster)", RegexOption.IGNORE_CASE)
    private val GPU = Regex("^(gpu|mtktsgpu|g3d)", RegexOption.IGNORE_CASE)
}

private data class DeviceHealth(val battery: BatteryInfo?, val cpu: Int?, val gpu: Int?)

/** The charge and the temperatures of the device; asked for only while this is on the screen. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun DeviceHealthBadges(modifier: Modifier = Modifier) {
    val context = LocalContext.current
    val health by produceState<DeviceHealth?>(null, context) {
        while (true) {
            value = withContext(Dispatchers.IO) {
                DeviceHealth(runCatching { readBattery(context) }.getOrNull(), ChipSensors.cpu(), ChipSensors.gpu())
            }
            delay(3_000)
        }
    }
    FlowRow(
        modifier = modifier,
        horizontalArrangement = Arrangement.spacedBy(6.dp),
        verticalArrangement = Arrangement.spacedBy(6.dp)
    ) {
        val now = health ?: return@FlowRow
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
        now.cpu?.let { HealthBadge(Icons.Rounded.Memory, "CPU $it°", "$temperature, CPU: $it °C", it >= 90) }
        now.gpu?.let { HealthBadge(Icons.Rounded.VideogameAsset, "GPU $it°", "$temperature, GPU: $it °C", it >= 90) }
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
