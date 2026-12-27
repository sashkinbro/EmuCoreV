// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.data.files

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assert.assertThrows
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.util.concurrent.CancellationException
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

class AppFileStoreTest {
    @get:Rule val temporary = TemporaryFolder()

    private lateinit var root: File
    private lateinit var second: File
    private lateinit var outside: File
    private lateinit var saves: File
    private lateinit var textures: File
    private lateinit var service: File
    private lateinit var store: AppFileStore

    @Before
    fun setUp() {
        root = temporary.newFolder("files")
        second = temporary.newFolder("second")
        outside = temporary.newFolder("files-of-another-app")
        saves = File(root, "sstates").apply { mkdir() }
        textures = File(root, "textures").apply { mkdir() }
        service = File(root, "inis").apply { mkdir() }
        store = AppFileStore(listOf(root, second), fixed = listOf(saves, textures), readOnly = listOf(service))
    }

    private fun File.with(name: String, text: String = name) = File(this, name).apply {
        parentFile?.mkdirs()
        writeText(text)
    }

    private fun assertProblem(problem: FileProblem, block: () -> Unit) =
        assertEquals(problem, assertThrows(FileProblemException::class.java) { block() }.problem)

    private fun assertNoLeftovers() = assertFalse(File(root, AppFileStore.STAGING).exists())

    private fun zip(name: String, vararg entries: Pair<String, String>) = File(textures, name).apply {
        ZipOutputStream(outputStream()).use { out ->
            entries.forEach { (path, text) ->
                out.putNextEntry(ZipEntry(path))
                out.write(text.toByteArray())
                out.closeEntry()
            }
        }
    }

    @Test
    fun nothingOutsideTheAppFoldersIsReached() {
        val foreign = outside.with("secret")
        assertFalse(store.contains(foreign))
        assertFalse(store.contains(File(saves, "../../files-of-another-app/secret")))
        assertProblem(FileProblem.PROTECTED) { store.list(outside) }
        assertProblem(FileProblem.PROTECTED) { store.copy(listOf(foreign), saves, FileConflict.REPLACE) }
        assertProblem(FileProblem.PROTECTED) { store.copy(listOf(saves.with("a")), outside, FileConflict.REPLACE) }
        assertProblem(FileProblem.PROTECTED) { store.delete(listOf(foreign)) }
        assertProblem(FileProblem.BAD_NAME) { store.rename(saves.with("b"), "../b") }
        assertTrue(foreign.exists())
    }

    @Test
    fun foldersOfTheEmulatorStayInPlace() {
        val inside = service.with("core.ini")
        assertProblem(FileProblem.PROTECTED) { store.delete(listOf(saves)) }
        assertProblem(FileProblem.PROTECTED) { store.rename(saves, "other") }
        assertProblem(FileProblem.PROTECTED) { store.move(listOf(saves), textures, FileConflict.REPLACE) }
        assertProblem(FileProblem.PROTECTED) { store.delete(listOf(root)) }
        assertProblem(FileProblem.PROTECTED) { store.delete(listOf(inside)) }
        assertProblem(FileProblem.PROTECTED) { store.createFolder(service, "new") }
        // A copy of such a folder must not get into the real one either.
        val copy = second.with("inis/core.ini", "changed").parentFile!!
        assertProblem(FileProblem.PROTECTED) { store.copy(listOf(copy), root, FileConflict.REPLACE) }
        assertEquals("core.ini", inside.readText())
        store.copy(listOf(service), saves, FileConflict.REPLACE)
        assertEquals("core.ini", File(saves, "inis/core.ini").readText())
        assertNoLeftovers()
    }

    @Test
    fun copyKeepsBothOrReplaces() {
        val file = saves.with("game.p2s", "new")
        textures.with("game.p2s", "old")
        store.copy(listOf(file), textures, FileConflict.KEEP_BOTH)
        assertEquals("old", File(textures, "game.p2s").readText())
        assertEquals("new", File(textures, "game (2).p2s").readText())
        store.copy(listOf(file), textures, FileConflict.REPLACE)
        assertEquals("new", File(textures, "game.p2s").readText())
        assertTrue(file.exists())
        assertNoLeftovers()
    }

    @Test
    fun foldersAreMerged() {
        saves.with("pack/a", "new a")
        saves.with("pack/sub/b", "new b")
        textures.with("pack/a", "old a")
        textures.with("pack/c", "old c")
        store.move(listOf(File(saves, "pack")), textures, FileConflict.REPLACE)
        assertEquals("new a", File(textures, "pack/a").readText())
        assertEquals("new b", File(textures, "pack/sub/b").readText())
        assertEquals("old c", File(textures, "pack/c").readText())
        assertFalse(File(saves, "pack").exists())
    }

    @Test
    fun fileNeverReplacesAFolder() {
        val file = saves.with("pack", "a file")
        textures.with("pack/a")
        store.copy(listOf(file), textures, FileConflict.REPLACE)
        assertTrue(File(textures, "pack/a").exists())
        assertEquals("a file", File(textures, "pack (2)").readText())
    }

    @Test
    fun folderDoesNotGoIntoItself() {
        val pack = saves.with("pack/sub/a").parentFile!!.parentFile!!
        assertProblem(FileProblem.INTO_ITSELF) { store.copy(listOf(pack), File(pack, "sub"), FileConflict.REPLACE) }
        assertProblem(FileProblem.INTO_ITSELF) { store.move(listOf(pack), pack, FileConflict.REPLACE) }
        assertTrue(File(pack, "sub/a").exists())
    }

    @Test
    fun moveInPlaceChangesNothingAndMoveToAnotherStorageWorks() {
        val file = saves.with("a")
        store.move(listOf(file), saves, FileConflict.KEEP_BOTH)
        assertEquals(listOf("a"), saves.list()!!.toList())
        saves.with("pack/b")
        store.move(listOf(file, File(saves, "pack")), second, FileConflict.REPLACE)
        assertEquals("a", File(second, "a").readText())
        assertEquals("pack/b", File(second, "pack/b").readText())
        assertTrue(saves.list()!!.isEmpty())
    }

    @Test
    fun knownFoldersInsideTheRootAreNotStoragesOfTheirOwn() {
        val nested = AppFileStore(listOf(root, saves, textures), fixed = listOf(saves, textures))
        nested.copy(listOf(textures.with("a")), saves, FileConflict.REPLACE, FileWork(active = {
            assertFalse(File(saves, AppFileStore.STAGING).exists())
            true
        }))
        assertEquals("a", File(saves, "a").readText())
        assertFalse(nested.canChange(saves))
        // Over a name that is taken, from one storage to another.
        second.with("b", "old")
        store.move(listOf(saves.with("b", "new")), second, FileConflict.REPLACE)
        assertEquals("new", File(second, "b").readText())
        assertFalse(File(saves, "b").exists())
    }

    @Test
    fun cancelledCopyLeavesNothing() {
        val file = saves.with("big", "x".repeat(600_000))
        textures.with("big", "old")
        var steps = 0
        val work = FileWork(active = { ++steps < 3 })
        assertThrows(CancellationException::class.java) { store.copy(listOf(file), textures, FileConflict.REPLACE, work) }
        assertEquals("old", File(textures, "big").readText())
        assertNoLeftovers()
    }

    @Test
    fun copyThatDoesNotFitIsNotStarted() {
        val full = AppFileStore(listOf(root), freeSpace = { 1000 })
        assertProblem(FileProblem.NO_SPACE) { full.copy(listOf(saves.with("a")), textures, FileConflict.REPLACE) }
        assertTrue(textures.list()!!.isEmpty())
    }

    @Test
    fun renameChecksTheName() {
        val file = saves.with("a.p2s")
        saves.with("b.p2s")
        assertProblem(FileProblem.NAME_TAKEN) { store.rename(file, "b.p2s") }
        for (bad in listOf("", " ", ".", "..", "a/b", "a:b", "x".repeat(300))) {
            assertProblem(FileProblem.BAD_NAME) { store.rename(file, bad) }
        }
        assertEquals("A.p2s", store.rename(file, "A.p2s").name)
        assertTrue("A.p2s" in saves.list()!!)
        assertEquals("Збереження 1.p2s", store.rename(File(saves, "A.p2s"), " Збереження 1.p2s ").name)
    }

    @Test
    fun zipIsUnpackedIntoItsOwnFolder() {
        val loose = zip("SLUS-20002.zip", "replacements/a.png" to "a", "readme.txt" to "r")
        assertEquals("SLUS-20002", store.unzippedName(loose))
        store.unzip(loose, textures, FileConflict.REPLACE)
        assertEquals("a", File(textures, "SLUS-20002/replacements/a.png").readText())
        assertEquals("r", File(textures, "SLUS-20002/readme.txt").readText())

        val packed = zip("download.zip", "SLES-50002/replacements/b.png" to "b", "__MACOSX/x" to "x")
        assertEquals("SLES-50002", store.unzippedName(packed))
        store.unzip(packed, textures, FileConflict.REPLACE)
        assertEquals("b", File(textures, "SLES-50002/replacements/b.png").readText())
        assertFalse(File(textures, "download").exists())
        assertNoLeftovers()
    }

    @Test
    fun badZipLeavesNothing() {
        val climbing = zip("evil.zip", "ok.txt" to "ok", "../../outside.txt" to "bad")
        assertProblem(FileProblem.BAD_ARCHIVE) { store.unzip(climbing, textures, FileConflict.REPLACE) }
        assertProblem(FileProblem.BAD_ARCHIVE) { store.unzip(textures.with("not.zip"), textures, FileConflict.REPLACE) }
        assertEquals(setOf("evil.zip", "not.zip"), textures.list()!!.toSet())
        assertFalse(File(temporary.root, "outside.txt").exists())
    }

    @Test
    fun listPutsFoldersFirstAndNumbersInOrder() {
        listOf("slot 10", "slot 9", "Alpha").forEach { saves.with(it) }
        File(saves, "zeta").mkdir()
        File(root, AppFileStore.STAGING).mkdir()
        assertEquals(listOf("zeta", "Alpha", "slot 9", "slot 10"), store.list(saves).map { it.file.name })
        assertTrue(store.list(root).none { it.file.name == AppFileStore.STAGING })
        store.clearLeftovers()
        assertNoLeftovers()
    }
}
