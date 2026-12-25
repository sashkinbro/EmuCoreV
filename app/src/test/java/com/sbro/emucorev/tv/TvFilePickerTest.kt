package com.sbro.emucorev.tv

import android.content.Intent
import android.net.Uri
import androidx.activity.result.ActivityResultRegistry
import androidx.activity.result.contract.ActivityResultContract
import androidx.activity.result.contract.ActivityResultContracts
import androidx.core.app.ActivityOptionsCompat
import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** In the TV interface the usual file requests of the screens open the app's own browser. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class TvFilePickerTest {
    private val askedSystem = ArrayList<ActivityResultContract<*, *>>()
    private val picker = TvFilePicker(object : ActivityResultRegistry() {
        override fun <I, O> onLaunch(requestCode: Int, contract: ActivityResultContract<I, O>, input: I, options: ActivityOptionsCompat?) {
            askedSystem += contract
        }
    })
    private val chosen = Uri.parse("content://chosen")

    private fun <I, O> ask(contract: ActivityResultContract<I, O>, input: I): MutableList<O> {
        val results = ArrayList<O>()
        picker.registry.register("test", contract) { results += it }.launch(input)
        return results
    }

    @Test
    fun fileAndFolderRequestsStayInTheApp() {
        val file = ask(ActivityResultContracts.OpenDocument(), arrayOf("*/*"))
        assertEquals(TvFileMode.FILE, picker.request?.mode)
        picker.finish(listOf(chosen))
        assertEquals(listOf<Uri?>(chosen), file)

        val files = ask(ActivityResultContracts.OpenMultipleDocuments(), arrayOf("image/png"))
        assertEquals(TvFileMode.FILES, picker.request?.mode)
        assertEquals(listOf("image/png"), picker.request?.mimeTypes)
        picker.finish(emptyList())
        assertEquals(listOf(emptyList<Uri>()), files)

        val folder = ask(ActivityResultContracts.OpenDocumentTree(), null)
        assertEquals(TvFileMode.FOLDER, picker.request?.mode)
        picker.finish(emptyList())
        assertEquals(listOf<Uri?>(null), folder)

        ask(ActivityResultContracts.CreateDocument("application/zip"), "backup.zip")
        assertEquals(TvFileMode.SAVE, picker.request?.mode)
        assertEquals("backup.zip", picker.request?.name)
        assertTrue(askedSystem.isEmpty())
    }

    @Test
    fun everythingElseGoesToTheSystem() {
        ask(ActivityResultContracts.RequestPermission(), "android.permission.CAMERA")
        ask(ActivityResultContracts.StartActivityForResult(), Intent("sign.in"))
        assertNull(picker.request)
        assertEquals(2, askedSystem.size)
    }

    @Test
    fun filesOfTheRightKindAreOffered() {
        fun fits(name: String, purpose: TvFilePurpose, vararg types: String) =
            fitsRequest(File(name), TvFileRequest(TvFileMode.FILE, purpose, types.toList()) {})
        fun fitsOne(name: String, extension: String) = fitsRequest(
            File(name), TvFileRequest(TvFileMode.FILE, TvFilePurpose.GAMES, emptyList(), setOf(extension)) {}
        )
        assertTrue(fitsOne("PSVUPDAT.PUP", "pup"))
        assertFalse(fitsOne("notes.txt", "pup"))
        assertTrue(fitsOne("game.vpk", "vpk"))
        assertFalse(fitsOne("cover.png", "vpk"))
        assertTrue(fits("cover.png", TvFilePurpose.OTHER, "image/*"))
        assertFalse(fits("song.mp3", TvFilePurpose.OTHER, "image/*"))
        assertTrue(fits("anything.xyz", TvFilePurpose.OTHER))
    }
}
