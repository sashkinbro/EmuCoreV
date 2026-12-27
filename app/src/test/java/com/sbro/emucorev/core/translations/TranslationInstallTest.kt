// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.core.translations

import com.sbro.emucorev.core.InstallerArchiveNativeFailure
import com.sbro.emucorev.core.NativeArchiveExpander
import com.sbro.emucorev.data.InstalledGameRepository
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayInputStream
import java.io.File
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest
import java.util.zip.ZipEntry
import java.util.zip.ZipInputStream
import java.util.zip.ZipOutputStream

/** From an archive in any of the shapes authors use to the folders the core reads, and back. */
class TranslationInstallTest {
    @get:Rule val folder = TemporaryFolder()
    private lateinit var ux0: File
    private lateinit var game: File
    private lateinit var store: TranslationStore
    private lateinit var installer: TranslationInstaller

    @Before fun setUp() {
        ux0 = folder.newFolder("ux0")
        game = File(ux0, "app/$GAME")
        listOf("eboot.bin", "data/Text/en.bin", "data/fonts/main.pvf", "data/movie.mp4", "sce_sys/param.sfo").forEach { put(File(game, it), "game:$it") }
        store = TranslationStore(ux0)
        installer = TranslationInstaller(store, unpack = ::unzip)
    }

    @Test fun everyShapeOfAnArchiveGivesTheSameLayer() {
        listOf(
            "rePatch/$GAME/data/text/en.bin",
            "ux0/repatch/$GAME/data/text/en.bin",
            "$GAME/data/text/en.bin",
            "Titan rus v1.2/$GAME (rePatch)/data/text/en.bin",
            "app/$GAME/data/text/en.bin",
            "ux0_/patch/$GAME/data/text/en.bin",
            "data/text/en.bin",
            "My translation/files/data/text/en.bin"
        ).forEachIndexed { index, path ->
            val result = install(zip(path to "new", "readme.txt" to "how to"), "shape-$index")
            assertEquals(path, 1, result.files)
            assertEquals(path, "new", File(ux0, "rePatch/$GAME/data/text/en.bin").readText())
        }
        assertUntouched()
    }

    @Test fun anUpdateLiesOverTheGameAndRePatchOverBoth() {
        install(zip("rePatch/$GAME/a" to "repatch", "app/$GAME/a" to "app", "app/$GAME/b" to "app", "patch/$GAME/b" to "patch", "app/$GAME/c" to "app"))
        assertEquals(listOf("repatch", "patch", "app"), listOf("a", "b", "c").map { File(ux0, "rePatch/$GAME/$it").readText() })
    }

    @Test fun additionalContentGoesToItsOwnPlace() {
        install(zip("rePatch/$GAME/data/text/en.bin" to "t", "reAddcont/$GAME/DLC1/text.bin" to "d"))
        assertEquals("d", File(ux0, "reAddcont/$GAME/DLC1/text.bin").readText())
        store.use(GAME, null)
        assertFalse(File(ux0, "reAddcont/$GAME").exists())
        store.use(GAME, "one")
        assertEquals("d", File(ux0, "reAddcont/$GAME/DLC1/text.bin").readText())
        // the way one of the catalogue's archives is laid out
        assertEquals(2, install(zip("read me.txt" to "r", "base/$GAME/data/text/en.bin" to "t", "dlc/$GAME/DLC2/text.bin" to "2"), "two").files)
        assertEquals("2", File(ux0, "reAddcont/$GAME/DLC2/text.bin").readText())
        assertEquals(listOf("data/text/en.bin"), layer())
    }

    @Test fun whichGameItIsNeverComesFromATranslation() {
        install(zip("rePatch/$GAME/sce_sys/param.sfo" to "x", "rePatch/$GAME/sce_sys/pic0.png" to "p", "rePatch/$GAME/.hidden" to "h", "rePatch/$GAME/Thumbs.db" to "h"))
        assertEquals(listOf("sce_sys/pic0.png"), layer())
    }

    @Test fun aNoteForThePlayerStaysOutButAFileOfTheGameDoesNot() {
        put(File(game, "Credits.txt"), "own")
        install(zip("data/text/en.bin" to "t", "credits.txt" to "c", "README.TXT" to "r"))
        assertEquals(listOf("credits.txt", "data/text/en.bin"), layer())
    }

    @Test fun anotherReleaseOfTheGameIsTakenWhenItsFilesAreTheSame() {
        val result = install(zip("rePatch/PCSE00999/data/text/en.bin" to "t", "rePatch/PCSE00999/data/new.bin" to "n"))
        assertEquals("PCSE00999", result.madeFor)
        assertEquals(2, result.files)
    }

    @Test fun ofSeveralReleasesTheOwnOneIsTaken() {
        val result = install(zip("rePatch/PCSE00999/data/text/en.bin" to "us", "rePatch/$GAME/data/text/en.bin" to "eu"))
        assertNull(result.madeFor)
        assertEquals("eu", File(ux0, "rePatch/$GAME/data/text/en.bin").readText())
    }

    @Test fun anotherGameIsRefusedAndNothingIsLeftBehind() {
        assertEquals("PCSE00999", failure(TranslationFailure.OTHER_GAME) { install(zip("rePatch/PCSE00999/level/one.bin" to "x")) }.message)
        failure(TranslationFailure.NOTHING_FOUND) { install(zip("photo.jpg" to "x")) }
        assertEquals(emptyList<InstalledTranslation>(), store.list(GAME))
        assertEquals(emptyList<String>(), File(ux0, "rePatch").walkTopDown().filter(File::isFile).map { it.name }.toList())
    }

    @Test fun archivesInsideAnArchiveAreOpened() {
        val inner = zip("$GAME/data/text/en.bin" to "eu").readBytes()
        val outer = File(folder.root, "outer.zip")
        ZipOutputStream(outer.outputStream()).use { out ->
            out.putNextEntry(ZipEntry("for EU.zip")); out.write(inner)
            out.putNextEntry(ZipEntry("read me.txt")); out.write(1)
        }
        install(outer)
        assertEquals("eu", File(ux0, "rePatch/$GAME/data/text/en.bin").readText())
        // only the name of the inner archive says which game it is
        val byName = File(folder.root, "by-name.zip")
        ZipOutputStream(byName.outputStream()).use { out -> out.putNextEntry(ZipEntry("$GAME.zip")); out.write(zip("new/file.bin" to "n").readBytes()) }
        assertEquals(1, install(byName).files)
    }

    @Test fun aPluginForTheConsoleIsReported() {
        assertTrue(install(zip("rePatch/$GAME/data/text/en.bin" to "t", "tai/ru.suprx" to "p")).needsPlugin)
        assertFalse(install(zip("rePatch/$GAME/module/libx.suprx" to "t")).needsPlugin)
    }

    @Test fun whatIsNotAnArchiveSaysWhy() {
        failure(TranslationFailure.DELTA_PATCH) { installer.unpackArchive(file("a.xdelta", byteArrayOf(0xD6.toByte(), 0xC3.toByte(), 0xC4.toByte(), 0))) }
        failure(TranslationFailure.UNSUPPORTED_ARCHIVE) { installer.unpackArchive(file("a.txt", "text".toByteArray())) }
        failure(TranslationFailure.NOT_READABLE) { installer.unpackArchive(File(folder.root, "nowhere.zip")) }
        val locked = TranslationInstaller(store, unpack = { _, _ -> throw InstallerArchiveNativeFailure(NativeArchiveExpander.ENCRYPTED_ARCHIVE) })
        failure(TranslationFailure.ENCRYPTED_ARCHIVE) { locked.unpackArchive(zip("a" to "b")) }
        assertEquals(emptyList<File>(), File(ux0, "rePatch/.off/.staging").listFiles().orEmpty().toList())
    }

    @Test fun aChosenFolderIsInstalledLikeAnArchive() {
        listOf("rePatch/$GAME/data/text/en.bin", "$GAME/data/text/en.bin", "data/text/en.bin", "unpacked/data/text/en.bin").forEachIndexed { index, path ->
            installer.unpackFolder(chosen(path to "new")).use {
                assertEquals(path, 1, installer.install(it, GAME, game, TranslationNote("folder-$index")).files)
            }
            assertEquals(path, "new", File(ux0, "rePatch/$GAME/data/text/en.bin").readText())
        }
        assertUntouched()
    }

    @Test fun aWrongFolderIsNoticedBeforeAnythingIsCopied() {
        var looked = 0
        val opened = { throw AssertionError("copied") }
        val everything = generateSequence { ChosenFile("Download/game-${looked++}.vpk", 1L shl 30, opened) }
        failure(TranslationFailure.TOO_BIG) { installer.unpackFolder(everything) }
        assertEquals(5, looked)
        failure(TranslationFailure.TOO_BIG) { installer.unpackFolder(generateSequence { ChosenFile("Photos/a", 1, opened) }) }
        failure(TranslationFailure.NOTHING_FOUND) { installer.unpackFolder(emptySequence()) }
        failure(TranslationFailure.NOT_READABLE) { installer.unpackFolder(sequenceOf(ChosenFile("a/b", 1) { null })) }
        assertEquals(emptyList<File>(), File(ux0, "rePatch/.off/.staging").listFiles().orEmpty().toList())
    }

    @Test fun aFullDeviceIsSaidBeforeAnythingIsCopied() {
        val full = TranslationInstaller(store, ::unzip, room = { 70L shl 20 }) { throw AssertionError("downloaded") }
        failure(TranslationFailure.NO_SPACE) { full.unpackFolder(sequenceOf(ChosenFile("a/b", 10L shl 20) { throw AssertionError("copied") })) }
        failure(TranslationFailure.NO_SPACE) { full.download(TranslationPackage("https://a.b/x.zip", sha256 = "0".repeat(64), size = 10L shl 20), File(folder.root, "p")) {} }
        full.unpackFolder(chosen("$GAME/a" to "small")).close()
        assertTrue(store.room() > 0)
    }

    @Test fun oneTranslationIsUsedAtATimeAndSwitchingKeepsBoth() {
        install(zip("$GAME/data/text/en.bin" to "uk", "$GAME/extra.bin" to "uk"), "uk")
        install(zip("$GAME/data/text/en.bin" to "ru"), "ru")
        assertEquals(listOf("ru" to true, "uk" to false), store.list(GAME).map { it.id to it.active })
        assertEquals(listOf("data/text/en.bin"), layer())
        store.use(GAME, "uk")
        assertEquals("switching moves nothing in the list", listOf("ru" to false, "uk" to true), store.list(GAME).map { it.id to it.active })
        assertEquals(listOf("data/text/en.bin", "extra.bin"), layer())
        assertEquals("uk", File(ux0, "rePatch/$GAME/data/text/en.bin").readText())
        store.use(GAME, null)
        assertFalse(File(ux0, "rePatch/$GAME").exists())
        assertEquals(listOf(false, false), store.list(GAME).map { it.active })
        assertUntouched()
    }

    @Test fun aNewVersionTakesThePlaceOfTheOldOne() {
        install(zip("$GAME/data/text/en.bin" to "1", "$GAME/gone.bin" to "1"), "uk")
        install(zip("$GAME/data/text/en.bin" to "2"), "uk")
        assertEquals(listOf("data/text/en.bin"), layer())
        assertEquals(1, store.list(GAME).size)
        assertFalse(File(ux0, "rePatch/.off/$GAME").exists())
    }

    @Test fun aFailedInstallationKeepsWhatWasThere() {
        install(zip("$GAME/data/text/en.bin" to "1"), "uk")
        val nowhere = File(ux0, "rePatch/.off/.staging/missing/prepared")
        try {
            // a file where the folder of the new one has to be written
            put(nowhere.parentFile!!, "x")
            store.install(GAME, nowhere, TranslationNote("uk"))
            fail("installed from nowhere")
        } catch (_: java.io.IOException) {
        }
        assertEquals("1", File(ux0, "rePatch/$GAME/data/text/en.bin").readText())
        assertEquals(listOf(true), store.list(GAME).map { it.active })
    }

    @Test fun filesPutThereByHandAreShownAndCanBeSwitched() {
        put(File(ux0, "rePatch/$GAME/data/text/en.bin"), "hand")
        val found = store.list(GAME).single()
        assertTrue(found.byHand && found.active)
        assertEquals(1, found.files)
        store.use(GAME, null)
        assertEquals(listOf(false), store.list(GAME).map { it.active })
        store.use(GAME, found.id)
        assertEquals("hand", File(ux0, "rePatch/$GAME/data/text/en.bin").readText())
        install(zip("$GAME/data/text/en.bin" to "new"), "uk")
        assertEquals(listOf(TranslationStore.BY_HAND to false, "uk" to true), store.list(GAME).map { it.id to it.active })
        assertTrue(store.list(GAME).first().byHand)
    }

    @Test fun anEmptyFolderIsNoTranslation() {
        File(ux0, "rePatch/$GAME").mkdirs()
        assertEquals(emptyList<InstalledTranslation>(), store.list(GAME))
        install(zip("$GAME/data/text/en.bin" to "new"), "uk")
        assertEquals("new", File(ux0, "rePatch/$GAME/data/text/en.bin").readText())
    }

    @Test fun deletingLeavesTheOthersAndTheGame() {
        install(zip("$GAME/data/text/en.bin" to "uk"), "uk")
        install(zip("$GAME/data/text/en.bin" to "ru"), "ru")
        assertTrue(store.delete(GAME, "ru"))
        assertEquals(listOf("uk"), store.list(GAME).map { it.id })
        assertFalse(File(ux0, "rePatch/$GAME").exists())
        assertTrue(store.delete(GAME, "uk"))
        assertEquals(emptyMap<String, List<InstalledTranslation>>(), store.listAll())
        assertUntouched()
    }

    @Test fun aDeletedGameTakesItsTranslationsWithIt() {
        install(zip("$GAME/data/text/en.bin" to "uk", "reAddcont/$GAME/DLC1/a" to "d"), "uk")
        install(zip("$GAME/data/text/en.bin" to "ru", "reAddcont/$GAME/DLC1/a" to "d"), "ru")
        InstalledGameRepository().pathsOfGame(GAME).forEach { File(ux0.parentFile, it).deleteRecursively() }
        assertEquals(emptyList<InstalledTranslation>(), store.list(GAME))
        assertEquals(emptyList<File>(), ux0.walkTopDown().filter(File::isFile).toList())
    }

    @Test fun namesThatLeaveTheFolderAreRefused() {
        listOf("../x" to "uk", GAME to "../uk", GAME to "", GAME to "a/b").forEach { (title, id) ->
            try {
                store.delete(title, id)
                fail("$title $id")
            } catch (_: IllegalArgumentException) {
            }
        }
        put(File(ux0, "rePatch/$GAME/${TranslationStore.NOTE}"), """{"id":"../../app"}""")
        put(File(ux0, "rePatch/$GAME/a.bin"), "a")
        assertEquals(TranslationStore.BY_HAND, store.list(GAME).single().id)
    }

    @Test fun aPackageOfTheCatalogueIsCheckedBeforeItIsUsed() {
        val bytes = zip("$GAME/data/text/en.bin" to "net").readBytes()
        val sum = MessageDigest.getInstance("SHA-256").digest(bytes).joinToString("") { "%02x".format(it) }
        val online = TranslationInstaller(store, ::unzip, open = { url -> Answer(url, if (url.endsWith("lost")) 404 else 200, bytes) })
        val target = File(folder.root, "package.part")
        var progress = 0f
        online.download(TranslationPackage("https://a.b/x.zip", sha256 = sum.uppercase()), target) { progress = it }
        assertEquals(1f, progress)
        assertTrue(bytes.contentEquals(target.readBytes()))
        failure(TranslationFailure.CHECKSUM) { online.download(TranslationPackage("https://a.b/x.zip", sha256 = "0".repeat(64)), target) {} }
        assertFalse(target.exists())
        failure(TranslationFailure.NETWORK) { online.download(TranslationPackage("https://a.b/lost", sha256 = sum), target) {} }
    }

    @Test fun theSameFileNameIsTheSameTranslation() {
        val id = TranslationInstaller.idOfFile("Русификатор Gravity Rush.zip")
        assertTrue(TranslationStore.isSafeId(id))
        assertEquals(id, TranslationInstaller.idOfFile("Русификатор Gravity Rush.zip"))
        assertFalse(TranslationInstaller.idOfFile("Українізатор.zip") == TranslationInstaller.idOfFile("Русификатор.zip"))
    }

    private fun install(archive: File, id: String = "one"): PreparedTranslation =
        installer.unpackArchive(archive).use { installer.install(it, GAME, game, TranslationNote(id = id, name = id)) }

    private fun layer(): List<String> = File(ux0, "rePatch/$GAME").let { root ->
        root.walkTopDown().filter(File::isFile).map { it.relativeTo(root).invariantSeparatorsPath }.filterNot { it.startsWith(".ecv/") }.sorted().toList()
    }

    private fun assertUntouched() = game.walkTopDown().filter(File::isFile).forEach {
        assertEquals("game:" + it.relativeTo(game).invariantSeparatorsPath, it.readText())
    }

    private fun failure(kind: TranslationFailure, block: () -> Unit): TranslationException {
        try {
            block()
        } catch (error: TranslationException) {
            assertEquals(kind, error.failure)
            return error
        }
        throw AssertionError("$kind expected")
    }

    private fun chosen(vararg files: Pair<String, String>) =
        files.asSequence().map { (path, text) -> ChosenFile(path, text.length.toLong()) { text.byteInputStream() } }

    private var archives = 0
    private fun zip(vararg files: Pair<String, String>): File = File(folder.root, "archive-${archives++}.zip").also { target ->
        ZipOutputStream(target.outputStream()).use { out -> files.forEach { (name, text) -> out.putNextEntry(ZipEntry(name)); out.write(text.toByteArray()) } }
    }

    /** As the unpacker of the core: only into a folder that is not there yet. */
    private fun unzip(archive: File, target: File) = ZipInputStream(archive.inputStream()).use { input ->
        if (target.exists()) throw InstallerArchiveNativeFailure(NativeArchiveExpander.IO_ERROR)
        generateSequence { input.nextEntry }.forEach { entry -> File(target, entry.name).also { it.parentFile!!.mkdirs() }.writeBytes(input.readBytes()) }
    }

    private fun file(name: String, bytes: ByteArray) = File(folder.root, name).also { it.writeBytes(bytes) }

    private fun put(file: File, text: String) {
        file.parentFile!!.mkdirs()
        file.writeText(text)
    }

    private class Answer(url: String, private val code: Int, private val body: ByteArray) : HttpURLConnection(URL(url)) {
        override fun connect() = Unit
        override fun disconnect() = Unit
        override fun usingProxy() = false
        override fun getResponseCode() = code
        override fun getContentLengthLong() = body.size.toLong()
        override fun getInputStream() = ByteArrayInputStream(body)
    }

    private companion object {
        const val GAME = "PCSB00720"
    }
}
