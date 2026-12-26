// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.vita

/** UI state for a launch whose initial game state is being restored. */
data class LaunchStateLoadingState(
    val requested: Boolean = false,
    val active: Boolean = false,
    val progress: Float = 0f,
    val terminal: Boolean = false
) {
    fun onNativeProgress(value: Float, active: Boolean): LaunchStateLoadingState {
        if (!requested || terminal) return this
        if (!active) {
            return if (this.active) copy(active = false, progress = 1f, terminal = true) else this
        }

        val safeProgress = if (value.isFinite()) value.coerceIn(0f, 1f) else progress
        return copy(active = true, progress = maxOf(progress, safeProgress))
    }

    fun onFailure(): LaunchStateLoadingState =
        if (requested && !terminal) copy(active = false, terminal = true) else this

    /** The next phase boundary above [progress]: the bar creeps towards it while the current phase has no measurable fraction. */
    fun nextMark(): Float = PROGRESS_MARKS.firstOrNull { it > progress } ?: 1f

    companion object {
        /**
         * Phase boundaries of the one loading bar (restore of the saved state, first guest frame, pipelines/textures/guest code of the
         * first frames, settling). Weights: the restore of the state took 25-45% of the whole load on the measured devices
         * (2.7-6.5 s of 8-20 s); the native side reports these values as floors (savestate.cpp begin_load_warmup, launch.cpp).
         */
        val PROGRESS_MARKS = floatArrayOf(0.35f, 0.60f, 0.85f, 0.95f)

        fun fromArguments(args: Array<String>?): LaunchStateLoadingState {
            if (args == null) return LaunchStateLoadingState()
            val stateIndex = args.indexOf("-loadstate")
            val hasStatePath = stateIndex >= 0 && stateIndex + 1 < args.size && args[stateIndex + 1].isNotBlank()
            return if (hasStatePath) {
                LaunchStateLoadingState(requested = true, active = true)
            } else {
                LaunchStateLoadingState()
            }
        }
    }
}
