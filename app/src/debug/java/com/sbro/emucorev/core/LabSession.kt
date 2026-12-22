package com.sbro.emucorev.core

import android.content.Context
import android.content.Intent
import android.os.SystemClock
import android.util.Log
import com.sbro.emucorev.BuildConfig

/** Parsed `ecv.lab*` extras of a lab launch (tools/oracles/lab/LAUNCH_CONTRACT.md). */
internal data class LabConfig(
    val runId: String,
    val frameCapture: Int?,
    val gpuTrace: Boolean,
    val frameCaptureOpts: String,
    val statsOverlay: Boolean,
    val perfIntervalSeconds: Int
) {
    companion object {
        const val EXTRA_LAB = "ecv.lab"
        const val EXTRA_RUN_ID = "ecv.lab.run_id"
        const val EXTRA_FRAME_CAPTURE = "ecv.lab.frame_capture"
        const val EXTRA_GPU_TRACE = "ecv.lab.gpu_trace"
        const val EXTRA_FRAME_CAPTURE_OPTS = "ecv.lab.frame_capture_opts"
        const val EXTRA_STATS_OVERLAY = "ecv.lab.stats_overlay"
        const val EXTRA_PERF_INTERVAL = "ecv.lab.perf_interval_s"
        const val DEFAULT_PERF_INTERVAL_S = 5
        const val MAX_FRAME_CAPTURE = 120 // the native capture hook caps at 120
        private val RUN_ID = Regex("[A-Za-z0-9._-]{1,64}")
        // options appended to the frame-capture flag content ("perdraw=0-60 mirror=1"): a conservative character set, it ends up in a file
        private val CAPTURE_OPTS = Regex("[A-Za-z0-9=,._ -]{0,200}")

        /** Null unless the intent asks for a lab launch with a well-formed run id. */
        fun fromIntent(intent: Intent?): LabConfig? {
            if (intent == null || !intent.getBooleanExtra(EXTRA_LAB, false)) return null
            val runId = intent.getStringExtra(EXTRA_RUN_ID)?.trim().orEmpty()
            if (!RUN_ID.matches(runId)) return null
            return LabConfig(
                runId = runId,
                frameCapture = if (intent.hasExtra(EXTRA_FRAME_CAPTURE))
                    intent.getIntExtra(EXTRA_FRAME_CAPTURE, 0).takeIf { it > 0 }?.coerceAtMost(MAX_FRAME_CAPTURE) else null,
                gpuTrace = intent.getBooleanExtra(EXTRA_GPU_TRACE, false),
                frameCaptureOpts = intent.getStringExtra(EXTRA_FRAME_CAPTURE_OPTS)?.trim().orEmpty().takeIf { CAPTURE_OPTS.matches(it) }.orEmpty(),
                statsOverlay = intent.getBooleanExtra(EXTRA_STATS_OVERLAY, true),
                perfIntervalSeconds = intent.getIntExtra(EXTRA_PERF_INTERVAL, DEFAULT_PERF_INTERVAL_S)
                    .takeIf { it > 0 } ?: DEFAULT_PERF_INTERVAL_S
            )
        }
    }
}

/** This source set belongs to the debug build and to the measuring build (-PecvPerf=true). */
private val LAB_BUILD = BuildConfig.DEBUG || BuildConfig.BUILD_TYPE == "perf"

/**
 * Debug-only lab launch contract. Release builds carry the no-op twin in src/release.
 * Nothing here persists a setting; the session lives and dies with the process.
 */
internal object LabSession {
    const val TAG = "ECVLAB"

    private var config: LabConfig? = null
    private var startedAtMs = 0L
    private var title = ""
    private var firstFrameLogged = false

    val active: Boolean get() = config != null

    /** False only when this lab session asked for the stats overlay off. */
    val statsOverlayAllowed: Boolean get() = config?.statsOverlay ?: true

    fun isLabIntent(intent: Intent?): Boolean = LAB_BUILD && LabConfig.fromIntent(intent) != null

    /**
     * `am start ... -a com.sbro.emucorev.action.LAB_EXIT` with this session's lab extras: leave the game the way a
     * user does (pause menu, then exit to the library) without killing the process, so the next lab launch runs in
     * the same process (run.py `then_title`, LAUNCH_CONTRACT.md). Only the running lab session's own run id counts.
     */
    fun isLabExitIntent(intent: Intent?): Boolean {
        val cfg = config ?: return false
        if (!LAB_BUILD || intent?.action != ACTION_LAB_EXIT) return false
        val requested = LabConfig.fromIntent(intent) ?: return false
        if (requested.runId != cfg.runId) return false
        Log.i(TAG, "exit_requested run=${cfg.runId} pid=${android.os.Process.myPid()}")
        return true
    }

    const val ACTION_LAB_EXIT = "com.sbro.emucorev.action.LAB_EXIT"

    /** Activity.onCreate: stamps the launch time. A task restored by the system is never a lab launch. */
    fun begin(intent: Intent?, restored: Boolean) {
        config = null
        firstFrameLogged = false
        if (!LAB_BUILD || restored) return
        if (intent != null && intent.flags and Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY != 0) return
        config = LabConfig.fromIntent(intent)
        startedAtMs = SystemClock.elapsedRealtime()
    }

    /** the session thread, after the launch request passed validation (native library is loaded). */
    fun accepted(titleId: String, args: Array<String>) {
        val cfg = config ?: return
        title = titleId
        val index = args.indexOf("-loadstate")
        val state = args.getOrNull(index + 1)?.takeIf { index >= 0 }.orEmpty()
        Log.i(TAG, "launch run=${cfg.runId} title=$titleId state=$state pid=${android.os.Process.myPid()}")
        runCatching { LabBridge.nativeConfigure(cfg.runId, titleId, cfg.perfIntervalSeconds, state.isNotEmpty(), cfg.frameCapture ?: 0, cfg.gpuTrace, cfg.frameCaptureOpts) }
            .onFailure { Log.w(TAG, "native lab hooks unavailable", it) }
    }

    /** Native render thread, the first presentation after a successful restore. */
    fun onStateFrameReady(context: Context) {
        val cfg = config ?: return
        val now = SystemClock.elapsedRealtime()
        if (firstFrameLogged) return
        firstFrameLogged = true
        Log.i(TAG, "first_frame run=${cfg.runId} ms_since_launch=${now - startedAtMs}")
        // The capture / gpu-trace flag files are created by the native lab hook (lab.cpp, after K presented frames),
        // independent of this callback, which sometimes never fires (B007); this line is how that is detected.
    }

    fun onDestroy() {
        val cfg = config ?: return
        Log.i(TAG, "exit run=${cfg.runId}")
        config = null
    }
}
