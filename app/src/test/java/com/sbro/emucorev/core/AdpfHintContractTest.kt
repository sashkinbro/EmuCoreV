package com.sbro.emucorev.core

import java.nio.file.Files
import java.nio.file.Path
import kotlin.io.path.readText
import org.junit.Assert.assertTrue
import org.junit.Test

/** Source contract for the ADPF hint session of the render loop (ported from EmuCoreX). */
class AdpfHintContractTest {
    private val app = sequenceOf(Path.of(System.getProperty("user.dir")), Path.of(System.getProperty("user.dir"), "app"))
        .first { Files.isDirectory(it.resolve("src/main")) }

    private fun native(path: String) = app.resolve("src/main/cpp/emucorev/ECV/ECV/$path").readText()

    @Test fun hintApiIsResolvedAtRuntimeAndRefusalsBackOff() {
        val source = native("renderer/src/android_adpf.cpp")
        assertTrue(source.contains("dlsym(library, \"APerformanceHint_createSession\")"))
        assertTrue("no NDK link against API 33 symbols", !source.contains("#include <android/performance_hint.h>"))
        assertTrue(source.contains("retry_after_ns_ = now_ns + kRetryBackoffNs"))
        assertTrue(native("renderer/CMakeLists.txt").contains("src/android_adpf.cpp"))
    }

    @Test fun renderLoopReportsFramesAndClosesTheSessionWhenPausedOrStopping() {
        // Whitespace-insensitive: only the order of the statements matters.
        val batch = native("renderer/src/batch.cpp").replace(Regex("\\s+"), " ")
        assertTrue(batch.contains("performance_hint.Frame(adpf::MonotonicNs(), adpf::TargetFrameNs(display.refresh_hz, frame_limit, display.flip_pace.vblanks()), gpu_busy_ns)"))
        assertTrue(batch.contains("if (state.android_menu_paused.load(std::memory_order_relaxed)) performance_hint.Pause();"))
        assertTrue(batch.contains("if (state.shell_suspended.load(std::memory_order_relaxed)) { performance_hint.Pause();"))
        assertTrue(batch.contains("performance_hint.Pause(); state.done_current();"))
    }
}
