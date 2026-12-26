// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.ui.settings

import android.content.Context
import android.hardware.Sensor
import android.hardware.SensorManager
import android.view.InputDevice
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.platform.LocalContext
import androidx.core.content.getSystemService
import com.sbro.emucorev.R
import com.sbro.emucorev.core.LocalTvUiEnvironment

/** Asked of the devices themselves: the system image of a TV may claim a touchscreen that is not there. */
internal fun hasTouchscreen(): Boolean =
    InputDevice.getDeviceIds().any { InputDevice.getDevice(it)?.supportsSource(InputDevice.SOURCE_TOUCHSCREEN) == true }

/** Whether the options of the on-screen controls are of any use here. */
@Composable
internal fun touchSettingsShown(): Boolean {
    val tv = LocalTvUiEnvironment.current.enabled
    return remember(tv) { !tv || hasTouchscreen() }
}

/** Whether the options of the gyroscope are of any use here. */
@Composable
internal fun gyroSettingsShown(): Boolean {
    val tv = LocalTvUiEnvironment.current.enabled
    val context = LocalContext.current
    return remember(tv, context) { !tv || context.hasGyroscope() }
}

internal fun Context.hasGyroscope(): Boolean =
    getSystemService<SensorManager>()?.getDefaultSensor(Sensor.TYPE_GYROSCOPE) != null
