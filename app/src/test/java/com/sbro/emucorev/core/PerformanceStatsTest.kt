package com.sbro.emucorev.core

import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class PerformanceStatsTest {
    @Test fun cpuUsesElapsedProcessTimeAndAllAvailableCores() {
        val meter = ProcessCpuMeter(4)
        assertNull(meter.sample(1000, 100))
        assertEquals(10.0, meter.sample(2000, 500)!!, 0.0001)
        assertEquals(0.0, meter.sample(3000, 500)!!, 0.0001)
        assertNull(meter.sample(3000, 500))
        assertNull(meter.sample(10, 2))
        assertEquals(25.0, meter.sample(1010, 1002)!!, 0.0001)
    }

    @Test fun gpuShareComesFromTheTimeTheRendererSaw() {
        assertEquals(1234L, parseNativePerformanceStats("""{"gpuBusyMs":1234}""").gpuBusyMs)
        assertEquals(0L, parseNativePerformanceStats("""{"gpuBusyMs":0}""").gpuBusyMs)
        for (text in listOf("{}", """{"gpuBusyMs":-1}""", """{"gpuBusyMs":"12"}""")) assertNull(parseNativePerformanceStats(text).gpuBusyMs)
        val meter = ProcessCpuMeter(1)
        assertNull(meter.sample(0, 5000))
        assertEquals(70.0, meter.sample(1000, 5700)!!, 0.0001)
        assertNull(meter.sample(2000, 3)) // another game: counted from zero
    }

    @Test fun kgslCounterUsesReportedIntervalAndRejectsInvalidCounters() {
        assertEquals(25.0, parseKgslBusyPercent(" 250 1000\n")!!, 0.0001)
        assertEquals(0.0, parseKgslBusyPercent("0 1000")!!, 0.0001)
        for (input in listOf("0 0", "1001 1000", "-1 1000", "1", "1 2 3", "no access", "999999999999999999999999 10")) {
            assertNull(input, parseKgslBusyPercent(input))
        }
    }

    @Test fun gpuLoadIsShownWithTheClockItWasMeasuredAt() {
        assertEquals(GpuClock(443, 903), parseKgslClock("443000000\n", "903000000"))
        assertEquals(GpuClock(443, null), parseKgslClock("443000000", null))
        assertEquals(GpuClock(443, null), parseKgslClock("443000000", "231000000"))
        for (input in listOf(null, "", "no access", "0", "-5", "443")) assertNull(input, parseKgslClock(input, "903000000"))
    }

    @Test fun nativeSnapshotDoesNotInventMissingOrMalformedMeasurements() {
        assertEquals(NativePerformanceStats(), parseNativePerformanceStats("{}"))
        val data = parseNativePerformanceStats("""{"fps":60,"frameMs":17,"gpu":"Adreno 740","core":"Vita3K 0.2.0","paused":false}""")
        assertEquals(60, data.fps)
        assertEquals(17, data.frameMs)
        assertEquals("Adreno 740", data.gpu)
        val invalid = parseNativePerformanceStats("""{"fps":-1,"frameMs":0,"gpu":""}""")
        assertNull(invalid.fps)
        assertNull(invalid.frameMs)
        assertNull(invalid.gpu)
        assertEquals(NativePerformanceStats(), parseNativePerformanceStats("broken"))
    }

    @Test fun frameGenerationShowsTheGameAndTheScreen() {
        assertEquals("30", parseNativePerformanceStats("""{"fps":30,"screenFps":0}""").frameRateText) // switched off: one number
        assertEquals("\u206630 → 60\u2069", parseNativePerformanceStats("""{"fps":30,"screenFps":60}""").frameRateText)
        // on, but it steps aside for a game that is slow already
        assertEquals("\u206627 → 27\u2069", parseNativePerformanceStats("""{"fps":27,"screenFps":27}""").frameRateText)
        assertNull(parseNativePerformanceStats("""{"screenFps":60}""").frameRateText)
    }

    @Test fun gpuModelsUseTheSameShortRendererNamesAsDeviceGpuInfo() {
        assertEquals("Adreno 750", parseGpuModelName("Qualcomm Adreno (TM) 750 Vulkan Driver 1.3.296"))
        assertEquals("Adreno 750", parseGpuModelName("Turnip Adreno (TM) 750"))
        assertEquals("Mali-G720 MC12", parseGpuModelName("Mali-G720 MC12 (Panfrost) Vulkan 1.3"))
        assertEquals("Xclipse 940", parseGpuModelName("Samsung Xclipse 940 Vulkan"))
    }

    @Test fun unknownAndSoftwareRenderersRetainNativeTextWithoutMisidentifyingHardware() {
        assertNull(parseGpuModelName("Qualcomm Vulkan Driver 1.3.280"))
        assertNull(parseGpuModelName("Adreno-like 750 driver"))
        assertNull(parseGpuModelName("Turnip SwiftShader Device"))
        assertNull(parseGpuModelName("Android Emulator OpenGL ES Translator"))

        val sample = parseNativePerformanceStats("""{"gpu":"Qualcomm Vulkan Driver 1.3.280"}""")
        assertEquals("Qualcomm Vulkan Driver 1.3.280", sample.gpu)
    }

    @Test fun cpuModelUsesTheSharedSocCatalogForMultipleVendorsAndUnknownFallback() {
        assertEquals("Snapdragon 8 Gen 3", MobileSocNameMapper.resolve("SM8650Q"))
        assertEquals("Dimensity 9500", MobileSocNameMapper.resolve("MT6993"))
        assertEquals("Exynos 2600", MobileSocNameMapper.resolve("s5e9965"))
        assertEquals("Google Tensor G5", MobileSocNameMapper.resolve("laguna"))
        assertEquals("Unknown SoC", MobileSocNameMapper.resolve("future_platform"))
    }

    @Test fun gpuLoadIsTheShareOfTheFullSpeedOfTheChip() {
        assertEquals(27.6, gpuShareOfFullSpeed(80.0, GpuClock(345, 1000))!!, 0.0001)
        assertEquals("at the highest clock nothing changes", 80.0, gpuShareOfFullSpeed(80.0, GpuClock(1000, 1000))!!, 0.0001)
        assertEquals("the highest clock is unknown", 80.0, gpuShareOfFullSpeed(80.0, GpuClock(345, null))!!, 0.0001)
        assertEquals("no clock at all (Mali)", 80.0, gpuShareOfFullSpeed(80.0, null)!!, 0.0001)
        assertNull(gpuShareOfFullSpeed(null, GpuClock(345, 1000)))
    }
}
