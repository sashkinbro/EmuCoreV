// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core

import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * The core lives as long as the process and the app owns config.yml: a core that reads the file only at its start runs every
 * game with the settings of that moment (0.3.8). What the functions do is tested in config_reload_tests.cpp; here it is
 * that the launch uses them.
 */
class SettingsReachTheGameContractTest {
    private val core = listOf(File("src/main"), File("app/src/main")).first { it.isDirectory }.resolve("cpp/emucorev")

    private fun code(path: String) = core.resolve(path).readText().lines().joinToString("\n") { it.substringBefore("//") }

    @Test fun everyLaunchReadsTheSettingsBeforeItUsesThem() {
        val launch = code("ECV/ECV/app/src/app.cpp").substringAfter("bool setup_game_launch(").substringBefore("\n}")
        val read = launch.indexOf("config::reload_config(emuenv.cfg)")
        assertTrue("the launch does not read the settings again", read >= 0)
        for (use in listOf("ensure_current_user", "set_app_info", "set_current_config")) {
            val at = launch.indexOf(use)
            assertTrue(use, at >= 0)
            assertTrue("$use goes with the settings of the last launch", read < at)
        }
    }

    /** Whoever writes the whole file from memory puts back what the user has changed since. */
    @Test fun theRunningCoreNeverWritesAllItsSettings() {
        val writers = core.walkTopDown().onEnter { it.name != "external" }.filter { it.extension == "cpp" }.flatMap { file ->
            Regex("""\b(?:config::)?(serialize_config)\(""").findAll(file.readText()).map { "${file.name}:${it.groupValues[1]}" }
        }.groupingBy { it }.eachCount().toSortedMap()
        assertEquals(
            "a new place writes the settings: store only the key it owns, as store_active_user does",
            sortedMapOf(
                "app.cpp:serialize_config" to 1, // the gamepad table, while the core starts
                "config.cpp:serialize_config" to 4 // itself, store_active_user, the command line, the first file
            ), writers
        )
    }
}
