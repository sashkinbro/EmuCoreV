// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.emulation

import com.sbro.emucorev.R
import com.sbro.emucorev.core.SaveStateResult

/** Why an in-game save-state action was not started. Shown to the user and logged. */
internal enum class SaveStateRefusal(val messageRes: Int) {
    NoGame(R.string.emulation_savestate_refused_no_game),
    Exiting(R.string.emulation_savestate_refused_exiting),
    Loading(R.string.emulation_savestate_refused_loading),
    Busy(R.string.emulation_savestate_refused_busy)
}

/** Why a save did not complete, by the native result category. Shown in a dialog the user must dismiss. */
internal enum class SaveStateFailure(val messageRes: Int) {
    NoSpace(R.string.emulation_savestate_failure_no_space),
    Storage(R.string.emulation_savestate_failure_storage),
    Internal(R.string.emulation_savestate_failure_internal),
    NotRunning(R.string.emulation_savestate_failure_not_running),
    Other(R.string.emulation_savestate_failed_toast)
}

internal fun saveStateFailureReason(status: String): SaveStateFailure = when (status) {
    SaveStateResult.STATUS_NO_SPACE -> SaveStateFailure.NoSpace
    SaveStateResult.STATUS_IO_ERROR -> SaveStateFailure.Storage
    SaveStateResult.STATUS_INTERNAL_ERROR -> SaveStateFailure.Internal
    SaveStateResult.STATUS_NOT_RUNNING -> SaveStateFailure.NotRunning
    else -> SaveStateFailure.Other
}

/** Returns the reason a save-state action must be refused right now, or null when it may start. */
internal fun saveStateRefusalReason(
    gameIdBlank: Boolean,
    exitInProgress: Boolean,
    launchStateLoading: Boolean,
    waitingForStateFrame: Boolean,
    saveStateBusy: Boolean
): SaveStateRefusal? = when {
    gameIdBlank -> SaveStateRefusal.NoGame
    exitInProgress -> SaveStateRefusal.Exiting
    launchStateLoading || waitingForStateFrame -> SaveStateRefusal.Loading
    saveStateBusy -> SaveStateRefusal.Busy
    else -> null
}
