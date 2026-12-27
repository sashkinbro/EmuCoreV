package com.sbro.emucorev.core

import java.io.File
import java.nio.file.Files
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class CoreMaintenanceTest {

    @Test
    fun `reset clears regenerable entries and keeps user data`() {
        val root = Files.createTempDirectory("core-maintenance").toFile()
        try {
            val perGame = File(root, "config").apply { mkdirs() }
            val gameConfig = File(perGame, "config_PCSA00011.xml").apply { writeText("<config/>") }
            File(root, "config.yml").writeText("core settings")
            val cache = File(root, "cache").apply { mkdirs() }
            File(cache, "shaders.bin").writeText("shaders")
            File(File(root, "shaderlog").apply { mkdirs() }, "log.txt").writeText("log")
            File(File(root, "texturelog").apply { mkdirs() }, "tex.txt").writeText("texture")

            val patches = File(root, "patch").apply { mkdirs() }
            val patchFile = File(patches, "patches.yml").apply { writeText("patches") }
            val playTime = File(root, "play_time.json").apply { writeText("time") }

            val deletedFiles = clearRegenerableCoreState(root)

            assertEquals(4, deletedFiles)
            // per-game settings are user data and must survive a core update
            assertTrue(gameConfig.isFile)
            assertEquals("<config/>", gameConfig.readText())
            assertFalse(File(root, "config.yml").exists())
            assertFalse(File(root, "cache").exists())
            assertFalse(File(root, "shaderlog").exists())
            assertFalse(File(root, "texturelog").exists())
            assertTrue(patchFile.isFile)
            assertEquals("patches", patchFile.readText())
            assertTrue(playTime.isFile)
            assertEquals("time", playTime.readText())
        } finally {
            root.deleteRecursively()
        }
    }

    @Test
    fun `a core update keeps the compiled shaders of every game and nothing else of the cache`() {
        val root = Files.createTempDirectory("core-maintenance-shaders").toFile()
        try {
            val shaders = File(root, "cache/shaders/PCSA00107/eboot.bin").apply { mkdirs() }
            val pipelines = File(shaders, "pipeline-cache-vk39-0.dat").apply { writeText("pipelines") }
            File(root, "cache/app_compat_db.xml").writeText("db")
            File(File(root, "cache/logs").apply { mkdirs() }, "ecv.log").writeText("log")

            assertEquals(2, clearRegenerableCoreState(root))

            assertEquals("pipelines", pipelines.readText())
            assertEquals(listOf("shaders"), File(root, "cache").list()?.toList())
            assertTrue(REGENERABLE_CORE_ENTRIES.none { isLeftOver(root, it) })

            File(root, "cache/stuck.bin").writeText("still here")
            assertTrue(isLeftOver(root, "cache"))
        } finally {
            root.deleteRecursively()
        }
    }

    @Test
    fun `a core update keeps what is known about the code of every game`() {
        val root = Files.createTempDirectory("core-maintenance-code").toFile()
        try {
            val known = File(File(root, "cache/guest-code").apply { mkdirs() }, "PCSB00106.bin").apply { writeText("EVGC") }
            File(root, "cache/app_compat_db.xml").writeText("db")

            assertEquals(1, clearRegenerableCoreState(root))

            assertEquals("EVGC", known.readText())
            assertTrue(REGENERABLE_CORE_ENTRIES.none { isLeftOver(root, it) })
        } finally {
            root.deleteRecursively()
        }
        // the core has to write where the reset leaves it alone
        val core = File("src/main/cpp/emucorev/ECV/ECV/interface.cpp").readText()
        assertTrue(core.contains("emuenv.cache_path / \"${KEPT_GUEST_CODE.removePrefix("cache/")}\" /"))
    }

    @Test
    fun `reset leaves a package that waits for its installation and ignores empty folders`() {
        val root = Files.createTempDirectory("core-maintenance-staging").toFile()
        try {
            val waiting = File(File(root, "cache/install_cache").apply { mkdirs() }, "PSVUPDAT.PUP").apply { writeText("SCEUF") }
            File(File(root, "cache/logs").apply { mkdirs() }, "ecv.log").writeText("log")

            assertEquals(1, clearRegenerableCoreState(root))

            assertEquals("SCEUF", waiting.readText())
            // the app start creates its folders again while the reset runs
            File(root, "cache/logs").mkdirs()
            File(root, "shaderlog").mkdirs()
            assertTrue(REGENERABLE_CORE_ENTRIES.none { isLeftOver(root, it) })
        } finally {
            root.deleteRecursively()
        }
    }

    @Test
    fun `reset tolerates a runtime root without regenerable entries`() {
        val root = Files.createTempDirectory("core-maintenance-empty").toFile()
        try {
            File(root, "patch").mkdirs()
            assertEquals(0, clearRegenerableCoreState(root))
        } finally {
            root.deleteRecursively()
        }
    }
}
