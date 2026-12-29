// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data

import org.junit.Assert.assertEquals
import org.junit.Test

class DeviceMarketNameTest {
    @Test
    fun aDeviceIsCalledWhatItIsSoldAs() {
        assertEquals("OnePlus 15", DeviceMarketName.name("OnePlus", "OnePlus", "CPH2747", listOf("OnePlus 15")))
        assertEquals("Lenovo Xiaoxin Pad Pro GT", DeviceMarketName.name("LENOVO", "Lenovo", "TB710FU", listOf("联想小新平板Pro GT", "Lenovo Xiaoxin Pad Pro GT")))
        assertEquals("Samsung Galaxy S24 Ultra", DeviceMarketName.name("samsung", "samsung", "SM-S928B"))
        assertEquals("Redmi Note 12 Pro", DeviceMarketName.name("Xiaomi", "Redmi", "22101316G", listOf("Redmi Note 12 Pro")))
        assertEquals("Google Pixel 8", DeviceMarketName.name("Google", "google", "Pixel 8"))
        assertEquals("Motorola edge 50", DeviceMarketName.name("motorola", "motorola", "motorola edge 50"))
        assertEquals("Anbernic RG556", DeviceMarketName.name("Anbernic", "UNISOC", "RG556"))
        assertEquals("MANGMI AIR X", DeviceMarketName.name("MANGMI", "MANGMI", "AIR X"))
        assertEquals("Android device", DeviceMarketName.name("unknown", "", ""))
    }

    @Test
    fun oldNamesArePutRightAndGoodOnesStay() {
        assertEquals("Samsung Galaxy S23", DeviceMarketName.corrected("samsung SM-S911B"))
        assertEquals("Samsung SM-X999", DeviceMarketName.corrected("samsung SM-X999"))
        assertEquals("Lenovo TB710FU", DeviceMarketName.corrected("LENOVO TB710FU"))
        assertEquals("OnePlus 15", DeviceMarketName.corrected("OnePlus 15"))
        assertEquals("Redmi Note 12 Pro", DeviceMarketName.corrected("Redmi Note 12 Pro"))
        assertEquals("Samsung Galaxy S24 Ultra", DeviceMarketName.corrected("Samsung Galaxy S24 Ultra"))
        assertEquals("", DeviceMarketName.corrected(""))
    }
}
