// SPDX-FileCopyrightText: 2026 EmuCore Team
/*
 * EmuCoreV project
 * Copyright (C) 2026 EmuCore Team
 */

package com.sbro.emucorev.core

import android.content.Context
import androidx.core.content.edit

/**
 * A custom GPU driver can kill the whole process while it loads or draws the first pictures, and it would be loaded again
 * at every start. A start is counted before the driver is loaded and taken back once the game has lived for a while;
 * after [LIMIT] starts in a row that were never taken back one launch goes with the system driver.
 * Used only in the Emulator process.
 */
internal class DriverStartGuard(context: Context) {
    private val starts = context.applicationContext.getSharedPreferences("driver_starts", Context.MODE_PRIVATE)

    fun failed(driver: String): Boolean = driver.isNotBlank() && starts.getInt(driver, 0) >= LIMIT

    /** On disk before the driver is touched: the process may not live long enough for a write in the background. */
    fun begin(driver: String) {
        if (driver.isNotBlank()) starts.edit(commit = true) { putInt(driver, starts.getInt(driver, 0) + 1) }
    }

    fun survived(driver: String) {
        if (driver.isNotBlank()) starts.edit(commit = true) { remove(driver) }
    }

    /** This launch goes without the driver. The next one tries it again, one more failure is enough then. */
    fun refused(driver: String) {
        if (driver.isNotBlank()) starts.edit(commit = true) { putInt(driver, LIMIT - 1) }
    }

    companion object {
        const val LIMIT = 2
        const val SURVIVED_AFTER_MS = 20_000L
    }
}
