// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.BatteryManager
import android.util.Log
import androidx.core.content.ContextCompat
import com.sbro.emucorev.core.vita.HostBridge

/** Keeps guest battery queries off the Android Binder path. One receiver lives with the app process. */
internal object HostBatteryMonitor {
    private var registered = false
    private val receiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) = publish(intent)
    }

    @Synchronized
    fun start(applicationContext: Context) {
        if (registered) return
        val sticky = try {
            ContextCompat.registerReceiver(
                applicationContext,
                receiver,
                IntentFilter(Intent.ACTION_BATTERY_CHANGED),
                ContextCompat.RECEIVER_NOT_EXPORTED
            )
        } catch (error: RuntimeException) {
            Log.w("HostBatteryMonitor", "Could not observe Android battery state", error)
            return
        }
        registered = true
        if (sticky != null) publish(sticky)
    }

    @Synchronized
    private fun publish(intent: Intent) {
        HostBridge.updateBattery(
            intent.getBooleanExtra(BatteryManager.EXTRA_PRESENT, false),
            intent.getIntExtra(BatteryManager.EXTRA_PLUGGED, -1),
            intent.getIntExtra(BatteryManager.EXTRA_STATUS, -1),
            intent.getIntExtra(BatteryManager.EXTRA_LEVEL, -1),
            intent.getIntExtra(BatteryManager.EXTRA_SCALE, -1)
        )
    }
}
