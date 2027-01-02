// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

/**
 * The proportions the picture of a game gets. The core draws it into the same area (renderer/screen_area.h holds the same
 * list, AspectRatioTest compares them), so a touch lands where the picture is.
 */
enum class AspectRatio(
    /** As config.yml, the game profiles and the core call it. */
    val key: String,
    private val ratio: Float
) {
    AUTO("auto", 960f / 544f),
    R4_3("4-3", 4f / 3f),
    R16_9("16-9", 16f / 9f),
    R10_7("10-7", 10f / 7f),
    R21_9("21-9", 21f / 9f),
    R20_9("20-9", 20f / 9f),
    R19_5_9("19.5-9", 19.5f / 9f),

    /** The whole screen, whatever proportions it has. */
    STRETCH("stretch", 0f);

    data class Area(val x: Float, val y: Float, val width: Float, val height: Float)

    /** Where the picture lies on a screen of this size: in the middle, as large as it fits. */
    fun areaOf(width: Float, height: Float): Area {
        if (width <= 0f || height <= 0f) return Area(0f, 0f, 0f, 0f)
        if (ratio <= 0f) return Area(0f, 0f, width, height)
        val pictureWidth = minOf(width, height * ratio)
        val pictureHeight = minOf(height, width / ratio)
        return Area((width - pictureWidth) / 2, (height - pictureHeight) / 2, pictureWidth, pictureHeight)
    }

    companion object {
        fun of(key: String): AspectRatio = entries.firstOrNull { it.key == key } ?: AUTO

        /** What the switch "stretch to the whole screen" of older versions stands for. */
        fun ofStretched(stretched: Boolean): AspectRatio = if (stretched) STRETCH else AUTO
    }
}
