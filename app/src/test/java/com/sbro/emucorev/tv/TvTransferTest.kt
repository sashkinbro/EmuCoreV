package com.sbro.emucorev.tv

import java.io.ByteArrayInputStream
import java.io.File
import java.net.HttpURLConnection
import java.net.InetAddress
import java.net.Socket
import java.net.URI
import java.net.URLEncoder
import java.util.concurrent.CopyOnWriteArrayList
import org.json.JSONObject
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** Files sent to the TV over Wi-Fi: where they land, and what the receiver answers to whom. */
@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class TvTransferTest {
    @get:Rule
    val temporary = TemporaryFolder()

    private lateinit var folder: File
    private lateinit var store: TvTransferStore
    private lateinit var server: TvTransferServer
    private val received = CopyOnWriteArrayList<String>()
    private val body = ByteArray(300_000) { (it * 31 % 251).toByte() }

    @Before
    fun start() {
        folder = File(temporary.root, "games").apply { mkdirs() }
        store = TvTransferStore(folder)
        server = TvTransferServer(InetAddress.getByName("127.0.0.1"), store, folder, { "<p>page</p>" }, object : TvTransferServer.Listener {
            override fun onProgress(name: String, received: Long, total: Long) = Unit
            override fun onReceived(file: File) {
                received += file.name
            }
            override fun onStopped() = Unit
        })
        server.start()
    }

    @After
    fun stop() = server.stop()

    private fun write(path: String, bytes: ByteArray, offset: Long = 0, total: Long = bytes.size.toLong()) =
        store.write(path, offset, bytes.size.toLong(), total, ByteArrayInputStream(bytes))

    @Test
    fun anInterruptedFileGoesOnWhereItStopped() {
        val half = body.copyOf(100_000)
        assertEquals(TvTransferStore.Result.Partial(100_000), write("Game.iso", half, total = 300_000))
        assertFalse(File(folder, "Game.iso").exists())
        assertEquals(100_000L, store.received("Game.iso"))
        assertEquals(TvTransferStore.Result.WrongOffset(100_000), write("Game.iso", half, offset = 50_000, total = 300_000))
        val done = write("Game.iso", body.copyOfRange(100_000, 300_000), offset = 100_000, total = 300_000)
        assertEquals(TvTransferStore.Result.Done(File(folder, "Game.iso")), done)
        assertArrayEquals(body, File(folder, "Game.iso").readBytes())
        assertEquals(listOf("Game.iso"), folder.list().orEmpty().toList())
    }

    @Test
    fun aFileThatIsThereAlreadyIsKept() {
        write("Game.iso", byteArrayOf(1))
        write("Game.iso", byteArrayOf(2))
        assertArrayEquals(byteArrayOf(1), File(folder, "Game.iso").readBytes())
        assertArrayEquals(byteArrayOf(2), File(folder, "Game (2).iso").readBytes())
    }

    @Test
    fun noNameLeadsOutOfTheFolder() {
        for (name in listOf("../../evil.iso", "..\\evil.iso", "/etc/evil.iso", "a/../../evil.iso")) write(name, byteArrayOf(1))
        assertEquals(listOf("games"), temporary.root.list().orEmpty().toList())
        assertEquals(TvTransferStore.Result.BadName, write("..", byteArrayOf(1)))
        assertEquals(TvTransferStore.Result.BadName, write("", byteArrayOf(1)))
        assertEquals(TvTransferStore.Result.BadName, write("a/".repeat(20) + "b.iso", byteArrayOf(1)))
    }

    @Test
    fun namesFitEveryFileSystem() {
        assertEquals("a_b_.iso", TvTransferStore.cleanName("a:b?.iso"))
        assertEquals("hidden", TvTransferStore.cleanName(" .hidden. "))
        assertNull(TvTransferStore.cleanName(" .. "))
        val long = TvTransferStore.cleanName("Гра😀".repeat(80) + ".iso")
        assertNotNull(long)
        assertTrue(long!!.toByteArray().size <= 200 && long.endsWith(".iso"))
        assertEquals(long, String(long.toByteArray()))
    }

    private fun request(path: String, method: String = "GET", pin: String? = server.pin, send: ByteArray? = null): Pair<Int, ByteArray> {
        val connection = URI("http://${server.host}$path").toURL().openConnection() as HttpURLConnection
        connection.requestMethod = method
        pin?.let { connection.setRequestProperty("X-Pin", it) }
        if (send != null) {
            connection.doOutput = true
            connection.setFixedLengthStreamingMode(send.size)
            connection.outputStream.use { it.write(send) }
        }
        val status = connection.responseCode
        return status to (if (status < 400) connection.inputStream else connection.errorStream)?.use { it.readBytes() }.let { it ?: ByteArray(0) }
    }

    @Test
    fun aBrowserSendsAndTakesFiles() {
        val name = "Гра & more (1).iso"
        val query = URLEncoder.encode(name, "UTF-8")
        assertEquals("<p>page</p>", String(request("/", pin = null).second))
        val (status, answer) = request("/api/upload?name=$query&offset=0&total=${body.size}", "PUT", send = body)
        assertEquals(200, status)
        assertEquals(body.size, JSONObject(String(answer)).getInt("received"))
        assertEquals(listOf(name), received.toList())
        val files = JSONObject(String(request("/api/files").second)).getJSONArray("files")
        assertEquals(name, files.getJSONObject(0).getString("name"))
        assertArrayEquals(body, request("/api/file?name=$query&pin=${server.pin}", pin = null).second)
        assertEquals(404, request("/api/file?name=..%2Fother").first)
        assertEquals(404, request("/etc/passwd").first)
    }

    @Test
    fun nothingIsGivenOrTakenWithoutTheCode() {
        assertEquals(403, request("/api/files", pin = null).first)
        assertEquals(403, request("/api/upload?name=a.iso&total=1", "PUT", pin = "wrong", send = byteArrayOf(1)).first)
        assertTrue(folder.list().orEmpty().isEmpty())
    }

    @Test
    fun aBrokenRequestDoesNotStopTheReceiver() {
        Socket("127.0.0.1", server.host.substringAfterLast(':').toInt()).use { it.getOutputStream().write("nonsense\r\n\r\n".toByteArray()) }
        assertEquals(200, request("/api/files").first)
    }

    @Test
    fun onlyAnAddressOfTheHomeNetworkIsShown() {
        fun pick(vararg names: String) = TvTransferServer.localAddress(names.asSequence().map(InetAddress::getByName))?.hostAddress
        assertEquals("192.168.1.7", pick("127.0.0.1", "fe80::1", "169.254.3.4", "192.168.1.7"))
        assertNull(pick("127.0.0.1", "169.254.3.4"))
    }
}
