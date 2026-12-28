package com.sbro.emucorev.core

import java.nio.file.Files
import java.nio.file.Path
import kotlin.io.path.readText
import org.junit.Assert.*
import org.junit.Test

class LaunchAndTouchRegressionContractTest {
    private val app = sequenceOf(Path.of(System.getProperty("user.dir")), Path.of(System.getProperty("user.dir"), "app"))
        .first { Files.isDirectory(it.resolve("src/main")) }
    private fun kotlin(path: String) = app.resolve("src/main/java/com/sbro/emucorev/$path").readText()
    private fun native(path: String) = app.resolve("src/main/cpp/emucorev/ECV/$path").readText()

    @Test fun launchPreparationIsOffMainThreadAndActivityDispatchReturnsToMain() {
        val launch = kotlin("core/VitaLaunchBridge.kt")
        assertTrue(launch.contains("suspend fun launchInstalledTitle"))
        assertTrue(launch.indexOf("withContext(Dispatchers.IO)") < launch.indexOf("hasInstalledFirmware(context)"))
        assertTrue(launch.contains("withContext(Dispatchers.Main.immediate) { context.startActivity(intent) }"))
        assertTrue(launch.contains("launchInFlight.compareAndSet(false, true)"))
        assertTrue(launch.contains("catch (cancelled: CancellationException)"))
        assertTrue(launch.substringAfter("finally {").contains("launchInFlight.set(false)"))
        val launchOnly = launch.substringAfter("private suspend fun launchInstalledTitle").substringBefore("fun installFirmware")
        assertFalse(launchOnly.contains("refreshAppsList()"))
    }

    @Test fun launchPreparationRunsInTheEmulatorProcessNotTheCaller() {
        val bridge = kotlin("core/VitaLaunchBridge.kt")
        val callerSide = bridge.substringAfter("private suspend fun launchInstalledTitle").substringBefore("fun installFirmware")
        for (preparation in listOf("ensureCoreUpdated", "migrateLegacySaveData", "syncEffectiveDriverForLaunch",
            "NativeLibraryLoader", "SaveStateAutomationPreferences", "validQuickStatePath")) {
            assertFalse("$preparation must not run in the caller process", callerSide.contains(preparation))
        }
        val emulator = kotlin("core/vita/Emulator.kt")
        val prepare = emulator.substringAfter("private fun prepareLaunch()").substringBefore("private fun abortLaunch")
        assertTrue(prepare.contains("GameLaunchPreparation.prepare(this, gameId)"))
        assertTrue(prepare.contains("validStatePath(gameId, explicitState)"))
        assertTrue(prepare.contains("sweepOrphans()"))
        assertTrue(prepare.contains("gate.release()"))
        val preparation = kotlin("core/GameLaunchPreparation.kt")
        for (step in listOf("ensureCoreUpdated()", "migrateLegacySaveData(context)", "syncEffectiveDriverForLaunch(titleId)")) {
            assertTrue(step, preparation.contains(step))
        }
        // Auto-load is decided from the Emulator process's own preferences.
        assertTrue(emulator.substringAfter("override fun getArguments()").contains("SaveStateAutomationPreferences(this, gameId)"))
        // Exit retires the retained task before the process is killed, and no longer blocks on the network.
        val exit = emulator.substringAfter("The firmware library has its own process").substringBefore("killProcess")
        assertTrue(exit.contains("finishAndRemoveTask()"))
        assertFalse(emulator.substringAfter("override fun quitAfterShutdown()").substringBefore("override fun onDestroy()")
            .contains("runBlocking { TrophyCloudRepository"))
    }

    // A game started before the app start had created the core (a shortcut, the welcome pages not finished) closed without a word.
    @Test fun gameWaitsForTheCoreBeforeItsSessionStarts() {
        val emulator = kotlin("core/vita/Emulator.kt")
        val prepare = emulator.substringAfter("private fun prepareLaunch()").substringBefore("private fun abortLaunch")
        val firmware = prepare.indexOf("Outcome.MissingFirmware ")
        val wait = prepare.indexOf("NativeLibraryLoader.ensureLoaded(this)")
        val check = prepare.indexOf("!com.sbro.emucorev.core.NativeLibraryLoader.isNativeSessionInitialized()")
        assertTrue(firmware in 0 until wait)
        assertTrue(wait < check)
        assertTrue(prepare.substring(check).substringBefore("}").contains("return abortLaunch(R.string.game_launch_failed)"))
        assertTrue(check < prepare.lastIndexOf("return true"))
        val main = emulator.substringAfter("runBlocking { TrophySyncSessionGate.shared.gameStarting() }").substringBefore("} finally {")
        assertTrue(main.indexOf("if (!prepareLaunch()) return") in 0 until main.indexOf("super.main()"))
    }

    @Test fun missingNativeAppStillRefreshesTheListOnDemand() {
        val setup = native("ECV/app/src/app.cpp").substringAfter("bool setup_game_launch").substringBefore("void prepare_game_launch_overlay")
        assertTrue(setup.indexOf("if (!set_app_info") < setup.indexOf("scan_apps"))
        assertTrue(setup.contains("!scan_apps(emuenv) || !set_app_info(emuenv, app_path)"))
        val lookup = kotlin("data/InstalledGameRepository.kt").substringAfter("fun findByTitleId").substringBefore("fun deleteByTitleId")
        assertTrue(lookup.indexOf("File(EmulatorStorage.ux0AppRoot") < lookup.indexOf("loadInstalledGames"))
        assertTrue(lookup.contains("takeIf(::isSafePathSegment)"))
    }

    @Test fun pauseAndLostFocusImmediatelyCancelTheWholeMultitouchStream() {
        val activity = kotlin("core/vita/Emulator.kt")
        val pause = activity.substringAfter("override fun onPause()").substringBefore("override fun onDestroy()")
        assertTrue(pause.indexOf("cancelActiveTouches()") < pause.indexOf("super.onPause()"))
        val focus = activity.substringAfter("override fun onWindowFocusChanged").substringBefore("override fun")
        assertTrue(focus.contains("cancelActiveTouches()"))
        assertTrue(focus.indexOf("cancelActiveTouches()") < focus.indexOf("super.onWindowFocusChanged"))
        val cancel = activity.substringAfter("private fun cancelActiveTouches()").substringBefore("private fun attachComposeOverlay()")
        assertTrue(cancel.contains("event.action = MotionEvent.ACTION_CANCEL"))
        assertTrue(cancel.contains("super.dispatchTouchEvent(event)"))
        assertTrue(cancel.contains("event.recycle()"))
        val overlay = kotlin("ui/emulation/EmulationOverlay.kt")
        assertTrue(overlay.contains("DisposableEffect(buttonTracker)"))
        assertTrue(overlay.contains("if (showTouchControls && inputResumed && controlSkin.loaded)"))
    }

    @Test fun virtualTriggerReleaseMatchesTheBundledSdlAxisRange() {
        // The overlay releases a trigger by sending the joystick range minimum; the core turns it into 0 (a trigger is 0..32767).
        val overlay = native("ECV/session/virtual_pad.cpp")
        assertTrue(overlay.contains("value ? 32767 : 0"))
        assertTrue(overlay.contains("(static_cast<int32_t>(value) + 32768) / 2"))
    }

    @Test fun nativeBufferKeepsAtomicAndNoncoherentSafetyChecks() {
        val renderer = native("ECV/renderer/src/vulkan/renderer.cpp")
        val nativeBuffer = renderer.substringAfter("case MappingMethod::NativeBuffer:").substringBefore("case MappingMethod::PageTable:")
        // the guest range is imported with the atomics probe on, before it becomes guest memory
        assertTrue(nativeBuffer.contains("mapped_memory_flags, true, imp, detail)"))
        assertTrue(nativeBuffer.contains("add_external_mapping(mem"))
        // a fresh buffer becomes guest memory only after its checked import (the cached-buffer path above it reuses a checked one)
        assertTrue(nativeBuffer.substringAfter("native_buffer::import(").contains("add_external_mapping(mem, address.address(), size, mapped_location)"))
        val importer = native("ECV/renderer/src/vulkan/native_buffer.cpp").substringAfter("ImportResult import(").substringBefore("namespace {")
        assertTrue(importer.contains("check_atomics && !test_arm64_atomics_on(cpu)"))
        assertTrue(importer.indexOf("test_arm64_atomics_on(cpu)") < importer.indexOf("allocateMemory"))
        assertTrue(importer.contains("if (out.memory_type < 0)"))
        assertTrue(renderer.contains("test_arm64_atomics_on(buffer.mapped_data)"))
        assertTrue(renderer.contains("native_buffer_supported(support_memory_mapping, support_android_buffer_import, support_unix_fd_import)"))
    }
}
