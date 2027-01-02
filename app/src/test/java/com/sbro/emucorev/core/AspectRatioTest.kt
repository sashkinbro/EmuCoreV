// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import com.sbro.emucorev.core.input.rearPointerPosition
import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/** The app places touches, the core draws: both have to mean the same area by the same name. */
class AspectRatioTest {
    private val header = listOf(File("src/main"), File("app/src/main")).first { it.isDirectory }
        .resolve("cpp/emucorev/ECV/ECV/renderer/include/renderer/screen_area.h").readText()

    private val screens = listOf(1920f to 1080f, 3200f to 2000f, 2712f to 1220f, 640f to 480f, 1080f to 2400f)

    @Test fun theCoreKnowsTheSameChoicesInTheSameOrder() {
        val names = Regex("""\{\s*"([\w.-]+)"\s*,""").findAll(header).map { it.groupValues[1] }.toList()
        assertEquals(AspectRatio.entries.map { it.key }, names)
    }

    @Test fun everyChoiceIsAsWideAsItSaysAndInTheMiddle() {
        val ratios = mapOf("auto" to 960f / 544, "4-3" to 4f / 3, "16-9" to 16f / 9, "10-7" to 10f / 7, "21-9" to 21f / 9, "20-9" to 20f / 9, "19.5-9" to 19.5f / 9)
        for (choice in AspectRatio.entries) for ((width, height) in screens) {
            val area = choice.areaOf(width, height)
            assertEquals(width, area.x * 2 + area.width, .5f)
            assertEquals(height, area.y * 2 + area.height, .5f)
            assertTrue(area.width > width - .5f || area.height > height - .5f)
            ratios[choice.key]?.let { assertEquals(choice.key, it, area.width / area.height, .001f) }
                ?: assertEquals("only the stretched picture has no proportions of its own", AspectRatio.STRETCH, choice)
        }
        assertEquals(AspectRatio.Area(0f, 0f, 2400f, 1080f), AspectRatio.STRETCH.areaOf(2400f, 1080f))
        assertEquals(AspectRatio.Area(0f, 0f, 0f, 0f), AspectRatio.R4_3.areaOf(0f, 1080f))
    }

    /** 960 x 544 are as good as 16:9; whoever wants another picture chooses it. */
    @Test fun withoutAChoiceThePictureIsAsOnTheConsole() {
        assertEquals("auto", VitaCoreConfig().aspectRatio)
        val (_, _, width, height) = AspectRatio.of(VitaCoreConfig().aspectRatio).areaOf(1920f, 1080f)
        assertEquals(960f / 544, width / height, .001f)
        assertTrue("no bars worth the name on a 16:9 screen", width > 1900f)
    }

    @Test fun anUnknownNameIsTheProportionsOfTheConsole() {
        assertEquals(AspectRatio.AUTO, AspectRatio.of(""))
        assertEquals(AspectRatio.AUTO, AspectRatio.of("5-4"))
        for (choice in AspectRatio.entries) assertEquals(choice, AspectRatio.of(choice.key))
    }

    @Test fun thePointerOnTheEdgeOfThePictureIsTheEdgeOfThePanel() {
        for (choice in AspectRatio.entries) {
            val area = choice.areaOf(2400f, 1080f)
            val (left, top) = rearPointerPosition(area.x, area.y, 2400, 1080, choice)!!
            val (right, bottom) = rearPointerPosition(area.x + area.width, area.y + area.height, 2400, 1080, choice)!!
            for ((wanted, got) in listOf(0f to left, 0f to top, 1f to right, 1f to bottom)) assertEquals(choice.key, wanted, got, .001f)
        }
    }
}
