// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.BatteryManager
import android.os.Build
import android.os.PowerManager
import android.os.SystemClock
import androidx.annotation.Keep
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import org.json.JSONObject

data class NativePerformanceStats(
    val fps: Int? = null,
    val frameMs: Int? = null,
    val gpu: String? = null,
    val core: String? = null,
    val width: Int? = null,
    val height: Int? = null,
    val paused: Boolean = false,
    /** How long the GPU worked for the emulator since the game was started, as the renderer sees it. */
    val gpuBusyMs: Long? = null,
    /** Pictures a second on the screen with those of the frame generator; null while it is off. */
    val screenFps: Int? = null
) {
    /**
     * The frames of the game and, with frame generation, those on the screen: "30 → 60". The marks around it keep the
     * order in a right-to-left language.
     */
    val frameRateText: String? get() = fps?.let { own -> screenFps?.let { "\u2066$own → $it\u2069" } ?: "$own" }
}

data class PerformanceStatsSample(
    val native: NativePerformanceStats = NativePerformanceStats(),
    val cpuPercent: Double? = null,
    val cpuModel: String? = null,
    val gpuPercent: Double? = null,
    /** The clock of the moment, already taken into account in [gpuPercent]. */
    val gpuClock: GpuClock? = null,
    val memoryMiB: Double? = null,
    val batteryCelsius: Double? = null,
    val thermalStatus: Int? = null
)

internal fun parseNativePerformanceStats(text: String): NativePerformanceStats = runCatching {
    val json = JSONObject(text)
    fun positive(key: String) = (json.opt(key) as? Number)?.toLong()
        ?.takeIf { it in 1..Int.MAX_VALUE }?.toInt()
    fun name(key: String) = (json.opt(key) as? String)?.trim()?.takeIf { it.isNotEmpty() }
    NativePerformanceStats(positive("fps"), positive("frameMs"), PerformanceHardwareLabels.gpu(name("gpu"), null)?.text, name("core"),
        positive("width"), positive("height"), json.optBoolean("paused", false),
        (json.opt("gpuBusyMs") as? Number)?.toLong()?.takeIf { it >= 0 }, positive("screenFps"))
}.getOrDefault(NativePerformanceStats())

data class GpuClock(val mhz: Int, val highestMhz: Int?)

/**
 * App CPU time divided by elapsed time and logical core count; not a guest CPU usage estimate.
 * With one core it is the busy share of anything that reports its busy time, such as the GPU.
 */
internal class ProcessCpuMeter(private val cores: Int) {
    private var previous: Pair<Long, Long>? = null
    fun sample(wallMs: Long, processMs: Long): Double? {
        val old = previous
        previous = wallMs to processMs
        if (old == null || wallMs <= old.first || processMs < old.second || cores <= 0) return null
        return ((processMs - old.second).toDouble() / (wallMs - old.first) / cores * 100).coerceIn(0.0, 100.0)
    }
}

/** KGSL reports busy and total for its last interval, not cumulative process counters. */
internal fun parseKgslBusyPercent(text: String): Double? {
    val parts = text.trim().split(Regex("\\s+"))
    if (parts.size != 2) return null
    val busy = parts[0].toLongOrNull() ?: return null
    val total = parts[1].toLongOrNull() ?: return null
    if (total <= 0 || busy < 0 || busy > total) return null
    return busy.toDouble() / total * 100
}

/** Both in Hz, as KGSL gives them; null when the clock is unreadable or makes no sense. */
internal fun parseKgslClock(current: String?, highest: String?): GpuClock? {
    fun mhz(text: String?) = text?.trim()?.toLongOrNull()?.div(1_000_000)?.takeIf { it in 1..10_000 }?.toInt()
    val now = mhz(current) ?: return null
    return GpuClock(now, mhz(highest)?.takeIf { it >= now })
}

/**
 * The driver lowers the clock while there is little to do, and the little then fills most of the time: 80 % of a chip that runs at a third
 * of its speed are 27 % of what it can do. Without the clocks the busy time is all that is known.
 */
internal fun gpuShareOfFullSpeed(busyPercent: Double?, clock: GpuClock?): Double? {
    val highest = clock?.highestMhz ?: return busyPercent
    return busyPercent?.times(clock.mhz.toDouble() / highest)
}

@Keep
object PerformanceStatsBridge {
    @Keep private external fun nativeSnapshot(): String
    private val calls = Mutex()

    // The native lifecycle mutex can wait behind Save/Load. Never acquire it on the UI thread.
    suspend fun snapshot(): NativePerformanceStats = withContext(Dispatchers.IO) {
        calls.withLock { parseNativePerformanceStats(runCatching { nativeSnapshot() }.getOrDefault("{}")) }
    }
}

class PerformanceStatsSampler(context: Context) {
    private val context = context.applicationContext
    private val cpu = ProcessCpuMeter(Runtime.getRuntime().availableProcessors())
    private val rendererGpu = ProcessCpuMeter(1)
    private val gpuBusy = File("/sys/class/kgsl/kgsl-3d0/gpubusy")
    private val gpuClock = File("/sys/class/kgsl/kgsl-3d0/gpuclk")
    private val gpuHighestClock = File("/sys/class/kgsl/kgsl-3d0/max_gpuclk")
    private val statusFile = File("/proc/self/status")

    suspend fun sample(): PerformanceStatsSample = withContext(Dispatchers.IO) {
        DeviceGpuInfoProvider.ensureLoaded(context)
        val native = PerformanceStatsBridge.snapshot()
        // VmRSS from /proc/self/status is O(1). Debug.getMemoryInfo walks /proc/self/smaps, which
        // takes the kernel mmap lock for ~10-15 ms and stalled the renderer (mprotect) once per
        // second while the overlay was visible.
        val memory = runCatching { statusFile.readText().let(::parseVmRssMib) }.getOrNull()
        val battery = runCatching { context.registerReceiver(null, IntentFilter(Intent.ACTION_BATTERY_CHANGED)) }
            .getOrNull()?.takeIf { it.hasExtra(BatteryManager.EXTRA_TEMPERATURE) }
            ?.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, 0)?.div(10.0)?.takeIf { it in -40.0..120.0 }
        val thermal = if (Build.VERSION.SDK_INT >= 29) runCatching {
            context.getSystemService(PowerManager::class.java)?.currentThermalStatus?.takeIf { it in 0..6 }
        }.getOrNull() else null
        // The documented KGSL interface counts the work of every app. Where there is none (Mali) or it may not be read, the renderer knows its own.
        val ownGpu = native.gpuBusyMs?.let { rendererGpu.sample(SystemClock.elapsedRealtime(), it) }
        val gpu = runCatching { gpuBusy.bufferedReader().use { it.readLine()?.let(::parseKgslBusyPercent) } }.getOrNull() ?: ownGpu
        val clock = if (gpu == null) null else parseKgslClock(runCatching { gpuClock.readText() }.getOrNull(), runCatching { gpuHighestClock.readText() }.getOrNull())
        PerformanceStatsSample(native, cpu.sample(SystemClock.elapsedRealtime(), android.os.Process.getElapsedCpuTime()),
            DeviceGpuInfoProvider.cpuName(), gpuShareOfFullSpeed(gpu, clock), clock, memory, battery, thermal)
    }
}

/** Resident set size in MiB from a /proc/<pid>/status text, or null when absent. */
internal fun parseVmRssMib(status: String): Double? {
    val line = status.lineSequence().firstOrNull { it.startsWith("VmRSS:") } ?: return null
    val kib = line.removePrefix("VmRSS:").trim().substringBefore(' ').toLongOrNull() ?: return null
    return if (kib > 0) kib / 1024.0 else null
}
