/*
 * EmuCoreV project
 * Copyright (C) 2026 EmuCoreV team
 */

package com.sbro.emucorev.core

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import java.io.File

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [29], manifest = Config.NONE)
class PlayTimeRepositoryTest {
    private val context = RuntimeEnvironment.getApplication()
    private val repository = PlayTimeRepository(context)
    private val file = File(EmulatorStorage.runtimeRoot(context), "play_time.json")

    @Before fun clean() {
        file.deleteRecursively()
    }

    @Test fun aSessionIsKept() {
        val session = repository.startSession("PCSA00001", "Game", startedAt = 1_000L)
        repository.finishSession(session?.id, endedAt = 61_000L)
        assertEquals(listOf(60_000L), PlayTimeRepository(context).loadSessions().map { it.durationMs })
    }

    /** The start of a game died here: its activity could not open the file. */
    @Test fun aFileThatCannotBeWrittenDoesNotStopTheGame() {
        // a folder that is not empty can be neither opened nor replaced
        assertTrue(File(file, "in the way").mkdirs())
        val session = repository.startSession("PCSA00001", "Game", startedAt = 1_000L)
        assertNotNull(session)
        repository.touchSession(session?.id, 2_000L)
        repository.finishSession(session?.id, 3_000L)
        repository.finishOpenSessions(4_000L)
        assertTrue(repository.loadSessions().isEmpty())
    }

    /** The folder is ours, so on Android a new file takes the place of one we may not write. Windows refuses that: then the old hours stay whole. */
    @Test fun aFileWeMayNotWriteLosesNothing() {
        repository.startSession("PCSA00001", "Game", startedAt = 1_000L).let { repository.finishSession(it?.id, 61_000L) }
        assertTrue(file.setReadOnly())
        val second = repository.startSession("PCSA00002", "Other", startedAt = 100_000L)
        assertNotNull(second)
        repository.finishSession(second?.id, 160_000L)
        val replaced = !System.getProperty("os.name").orEmpty().startsWith("Windows")
        assertEquals(if (replaced) listOf("PCSA00001", "PCSA00002") else listOf("PCSA00001"), repository.loadSessions().map { it.titleId })
        file.setWritable(true)
    }

    @Test fun nothingIsLeftBesideTheFile() {
        repository.startSession("PCSA00001", "Game", startedAt = 1_000L)
        assertEquals(emptyList<String>(), file.parentFile?.list { _, name -> name.endsWith(".tmp") }?.toList())
    }
}
