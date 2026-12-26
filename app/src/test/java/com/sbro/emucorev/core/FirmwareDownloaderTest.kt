package com.sbro.emucorev.core

import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Before
import org.junit.Test
import java.io.File
import java.io.OutputStream
import java.net.ServerSocket
import java.net.Socket
import java.nio.file.Files
import java.security.MessageDigest
import java.util.concurrent.atomic.AtomicInteger
import kotlin.concurrent.thread

class FirmwareDownloaderTest {
    private lateinit var dir: File
    private val servers = mutableListOf<MockServer>()

    /** Tiny HTTP/1.0-style server: reads the request head, lets [respond] write the raw response, closes. */
    private class MockServer(private val respond: (head: List<String>, out: OutputStream) -> Unit) {
        private val socket = ServerSocket(0)
        val requests = AtomicInteger()
        val url: String get() = "http://127.0.0.1:${socket.localPort}/firmware.pup"
        private val worker = thread(isDaemon = true) {
            while (!socket.isClosed) {
                val client: Socket = try {
                    socket.accept()
                } catch (_: Exception) {
                    break
                }
                requests.incrementAndGet()
                runCatching {
                    val head = client.getInputStream().bufferedReader().let { reader ->
                        generateSequence { reader.readLine()?.takeIf(String::isNotEmpty) }.toList()
                    }
                    respond(head, client.getOutputStream())
                    client.getOutputStream().flush()
                }
                runCatching { client.close() }
            }
        }

        fun close() {
            runCatching { socket.close() }
            worker.join(2000)
        }
    }

    private fun serve(respond: (OutputStream) -> Unit) = MockServer { _, out -> respond(out) }.also { servers += it }

    private fun serveRequests(respond: (List<String>, OutputStream) -> Unit) = MockServer(respond).also { servers += it }

    /** The byte a request wants to go on from, 0 for the whole file. */
    private fun rangeStart(head: List<String>): Int =
        head.firstOrNull { it.startsWith("Range:", ignoreCase = true) }
            ?.substringAfter("bytes=")?.substringBefore('-')?.trim()?.toInt() ?: 0

    /** Answers like Sony's servers: the rest of the file from the asked byte on, but at most [most] bytes at a time. */
    private fun piecewise(data: ByteArray, most: Int): (List<String>, OutputStream) -> Unit = { head, out ->
        val from = rangeStart(head)
        out.write(
            (if (from > 0) "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes $from-${data.size - 1}/${data.size}\r\n" else "HTTP/1.1 200 OK\r\n")
                .plus("Content-Length: ${data.size - from}\r\nConnection: close\r\n\r\n").toByteArray()
        )
        out.write(data, from, minOf(most, data.size - from))
    }

    private fun downloader() = FirmwareDownloader(sleep = {})

    private fun fakePup(size: Int, fill: Int = 7): ByteArray =
        ByteArray(size) { fill.toByte() }.also { "SCEUF".toByteArray().copyInto(it) }

    private fun sha256(data: ByteArray) = MessageDigest.getInstance("SHA-256").digest(data).joinToString("") { "%02x".format(it) }

    private fun sourceFor(data: ByteArray, url: String = "http://unused.invalid/x.pup") = FirmwareSource(
        kind = FirmwareKind.Base,
        version = "test",
        url = url,
        sizeBytes = data.size.toLong(),
        sha256 = sha256(data),
        fileName = "TEST.PUP"
    )

    private fun ok(body: ByteArray, announce: Long = body.size.toLong()): (OutputStream) -> Unit = { out ->
        out.write("HTTP/1.1 200 OK\r\nContent-Length: $announce\r\nConnection: close\r\n\r\n".toByteArray())
        out.write(body)
    }

    private fun assertNoLeftovers() {
        assertFalse("final file must not exist", File(dir, "TEST.PUP").exists())
        assertFalse(".part must be deleted", File(dir, "TEST.PUP.part").exists())
    }

    private fun expectFailure(reason: FirmwareDownloadException.Reason, block: () -> Unit) {
        try {
            block()
            fail("expected $reason")
        } catch (error: FirmwareDownloadException) {
            assertEquals(error.message, reason, error.reason)
        }
    }

    @Before
    fun setUp() {
        dir = Files.createTempDirectory("fwdl").toFile()
    }

    @After
    fun tearDown() {
        servers.forEach { it.close() }
        dir.deleteRecursively()
    }

    @Test
    fun goodDownloadIsKeptAndReportsProgress() {
        val data = fakePup(1_300_000)
        val server = serve(ok(data))
        val progress = mutableListOf<Pair<Long, Long>>()
        val file = downloader().download(sourceFor(data), dir, listOf(server.url)) { done, total -> progress += done to total }
        assertTrue(file.isFile)
        assertEquals("TEST.PUP", file.name)
        assertTrue(data.contentEquals(file.readBytes()))
        assertFalse(File(dir, "TEST.PUP.part").exists())
        assertEquals(data.size.toLong() to data.size.toLong(), progress.last())
        assertTrue(progress.size >= 2)
    }

    @Test
    fun serverClosingEarlyFailsAndRemovesPart() {
        val data = fakePup(900_000)
        // Announces the full length but the connection ends after 40%.
        val server = serve(ok(data.copyOf(360_000), announce = data.size.toLong()))
        // HttpURLConnection reports a premature EOF on a fixed-length body as an IOException (NETWORK); an implementation
        // that returns -1 instead is caught by the length check (TRUNCATED). Either way the download must fail.
        try {
            downloader().download(sourceFor(data), dir, listOf(server.url))
            fail("a truncated stream must not be accepted")
        } catch (error: FirmwareDownloadException) {
            assertTrue(error.reason.toString(), error.reason == FirmwareDownloadException.Reason.NETWORK || error.reason == FirmwareDownloadException.Reason.TRUNCATED)
        }
        assertNoLeftovers()
    }

    @Test
    fun shortBodyWithoutContentLengthStillFailsOnPinnedSize() {
        val data = fakePup(500_000)
        val server = serve { out ->
            out.write("HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n".toByteArray())
            out.write(data, 0, 123_456)
        }
        expectFailure(FirmwareDownloadException.Reason.TRUNCATED) {
            downloader().download(sourceFor(data), dir, listOf(server.url))
        }
        assertNoLeftovers()
    }

    @Test
    fun wrongMagicIsRejected() {
        val good = fakePup(200_000)
        val wrong = good.copyOf().also { "<html".toByteArray().copyInto(it) }
        val server = serve(ok(wrong))
        expectFailure(FirmwareDownloadException.Reason.NOT_PUP) {
            downloader().download(sourceFor(good), dir, listOf(server.url))
        }
        assertNoLeftovers()
    }

    @Test
    fun hashMismatchIsRejected() {
        val good = fakePup(200_000)
        val tampered = good.copyOf().also { it[150_000] = 99 }
        val server = serve(ok(tampered))
        expectFailure(FirmwareDownloadException.Reason.HASH_MISMATCH) {
            downloader().download(sourceFor(good), dir, listOf(server.url))
        }
        assertNoLeftovers()
    }

    @Test
    fun httpErrorIsANetworkFailure() {
        val data = fakePup(1000)
        val server = serve { out -> out.write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n".toByteArray()) }
        expectFailure(FirmwareDownloadException.Reason.NETWORK) {
            downloader().download(sourceFor(data), dir, listOf(server.url))
        }
        assertNoLeftovers()
    }

    @Test
    fun fallsBackToTheSecondUrlOnlyWhenTheFirstCannotConnect() {
        val data = fakePup(300_000)
        val good = serve(ok(data))
        val deadPort = ServerSocket(0).use { it.localPort } // closed again: connection refused
        val file = downloader().download(
            sourceFor(data), dir,
            listOf("http://127.0.0.1:$deadPort/x", good.url)
        )
        assertTrue(data.contentEquals(file.readBytes()))
        assertEquals(1, good.requests.get())
    }

    @Test
    fun aCorruptFirstUrlDoesNotFallBackToTheSecond() {
        val good = fakePup(300_000)
        val tampered = good.copyOf().also { it[200_000] = 1 }
        val first = serve(ok(tampered))
        val second = serve(ok(good))
        expectFailure(FirmwareDownloadException.Reason.HASH_MISMATCH) {
            downloader().download(sourceFor(good), dir, listOf(first.url, second.url))
        }
        assertEquals(1, first.requests.get())
        assertEquals(0, second.requests.get())
        assertNoLeftovers()
    }

    @Test
    fun brokenStreamOnTheFirstUrlFallsBackAndSucceeds() {
        val good = fakePup(300_000)
        // Resets in the middle of the announced body: an I/O error, not a validation result.
        val first = serve { out ->
            out.write("HTTP/1.1 200 OK\r\nContent-Length: ${good.size}\r\nConnection: close\r\n\r\n".toByteArray())
            out.write(good, 0, 1000)
            throw java.io.IOException("simulated reset")
        }
        val second = serve(ok(good))
        val file = downloader().download(sourceFor(good), dir, listOf(first.url, second.url))
        assertTrue(good.contentEquals(file.readBytes()))
        assertEquals(1, second.requests.get())
    }

    @Test
    fun directSonyUrlErrorUsesRelayAsSecondBranch() {
        val good = fakePup(300_000)
        val direct = serve { out ->
            out.write("HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n".toByteArray())
        }
        val relay = serve(ok(good))
        val file = downloader().downloadWithFallback(
            source = sourceFor(good, direct.url),
            directory = dir,
            urls = listOf(direct.url),
            fallbackUrls = listOf(relay.url)
        )

        assertTrue(good.contentEquals(file.readBytes()))
        assertEquals(1, direct.requests.get())
        assertEquals(1, relay.requests.get())
    }

    @Test
    fun failedOracleBranchFallsThroughToCloudflareWithoutChangingDirectFirstOrder() {
        val good = fakePup(300_000)
        val direct = serve { out -> out.write("HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n".toByteArray()) }
        val oracle = serve { out -> out.write("HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\nConnection: close\r\n\r\n".toByteArray()) }
        val cloudflare = serve(ok(good))

        val file = downloader().downloadWithFallbacks(
            source = sourceFor(good, direct.url),
            directory = dir,
            urls = listOf(direct.url),
            fallbackBranches = listOf(listOf(oracle.url), listOf(cloudflare.url))
        )

        assertTrue(good.contentEquals(file.readBytes()))
        assertEquals(1, direct.requests.get())
        assertEquals(1, oracle.requests.get())
        assertEquals(1, cloudflare.requests.get())
    }

    @Test
    fun invalidOracleBytesAreRejectedBeforeTryingCloudflare() {
        val good = fakePup(300_000)
        val direct = serve { out -> out.write("HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n".toByteArray()) }
        val oracle = serve(ok(good.copyOf().also { it[200_000] = 9 }))
        val cloudflare = serve(ok(good))

        val file = downloader().downloadWithFallbacks(
            source = sourceFor(good, direct.url),
            directory = dir,
            urls = listOf(direct.url),
            fallbackBranches = listOf(listOf(oracle.url), listOf(cloudflare.url))
        )

        assertTrue(good.contentEquals(file.readBytes()))
        assertEquals(1, oracle.requests.get())
        assertEquals(1, cloudflare.requests.get())
    }

    @Test
    fun successfulDirectSonyDownloadNeverContactsRelay() {
        val good = fakePup(300_000)
        val direct = serve(ok(good))
        val relay = serve(ok(good))
        val file = downloader().downloadWithFallback(
            source = sourceFor(good, direct.url),
            directory = dir,
            urls = listOf(direct.url),
            fallbackUrls = listOf(relay.url)
        )

        assertTrue(good.contentEquals(file.readBytes()))
        assertEquals(1, direct.requests.get())
        assertEquals(0, relay.requests.get())
    }

    @Test
    fun relayIsTriedAfterA200BlockPageButItsBytesStillMustMatchPinnedHash() {
        val good = fakePup(300_000)
        val blockPage = good.copyOf().also { "<html".toByteArray().copyInto(it) }
        val direct = serve(ok(blockPage))
        val relay = serve(ok(good))
        val file = downloader().downloadWithFallback(
            source = sourceFor(good, direct.url),
            directory = dir,
            urls = listOf(direct.url),
            fallbackUrls = listOf(relay.url)
        )
        assertTrue(good.contentEquals(file.readBytes()))
        assertEquals(1, relay.requests.get())
        assertTrue(file.delete()) // a finished file would be used as it is

        val tamperedRelay = serve(ok(good.copyOf().also { it[200_000] = 3 }))
        expectFailure(FirmwareDownloadException.Reason.HASH_MISMATCH) {
            downloader().downloadWithFallback(
                source = sourceFor(good, direct.url),
                directory = dir,
                urls = listOf(direct.url),
                fallbackUrls = listOf(tamperedRelay.url)
            )
        }
        assertEquals(1, tamperedRelay.requests.get())
        assertNoLeftovers()
    }

    @Test
    fun cancelledDirectAttemptDoesNotStartRelay() {
        val good = fakePup(300_000)
        val direct = serve(ok(good))
        val relay = serve(ok(good))
        expectFailure(FirmwareDownloadException.Reason.CANCELLED) {
            downloader().downloadWithFallback(
                source = sourceFor(good, direct.url),
                directory = dir,
                urls = listOf(direct.url),
                fallbackUrls = listOf(relay.url),
                isCancelled = { true }
            )
        }
        assertEquals(0, direct.requests.get())
        assertEquals(0, relay.requests.get())
        assertNoLeftovers()
    }

    @Test
    fun relayUrlsUseDistinctOracleAndCloudflareBranches() {
        assertEquals("https://92.5.95.135/firmware/base", FirmwareSources.oracleRelayUrl(FirmwareKind.Base))
        assertEquals("https://92.5.95.135/firmware/update", FirmwareSources.oracleRelayUrl(FirmwareKind.Update))
        assertEquals(
            "https://emucorev-psvita-firmware-relay.kyivstar19971502.workers.dev/firmware/base",
            FirmwareSources.cloudflareRelayUrl(FirmwareKind.Base)
        )
    }

    @Test
    fun cancelStopsTheTransferAndDeletesPart() {
        val data = fakePup(3_000_000)
        val server = serve(ok(data))
        var calls = 0
        expectFailure(FirmwareDownloadException.Reason.CANCELLED) {
            downloader().download(sourceFor(data), dir, listOf(server.url), isCancelled = { ++calls > 3 })
        }
        assertNoLeftovers()
    }

    @Test
    fun staleFilesFromEarlierAttemptsAreReplaced() {
        File(dir, "TEST.PUP").writeText("old")
        File(dir, "TEST.PUP.part").writeText("old part")
        val data = fakePup(50_000)
        val server = serve(ok(data))
        val file = downloader().download(sourceFor(data), dir, listOf(server.url))
        assertTrue(data.contentEquals(file.readBytes()))
    }

    @Test
    fun brokenConnectionsGoOnFromTheByteTheyStoppedAt() {
        val data = ByteArray(1_000_000) { (it * 31 / 7).toByte() }.also { "SCEUF".toByteArray().copyInto(it) }
        val asked = java.util.Collections.synchronizedList(mutableListOf<Int>())
        val answer = piecewise(data, most = 300_000)
        val server = serveRequests { head, out -> asked += rangeStart(head); answer(head, out) }
        val file = downloader().download(sourceFor(data), dir, listOf(server.url))
        assertTrue(data.contentEquals(file.readBytes()))
        assertEquals(listOf(0, 300_000, 600_000, 900_000), asked)
    }

    @Test
    fun theNextProviderGoesOnWhereTheLastOneStopped() {
        val data = fakePup(500_000)
        val first = serveRequests { head, out ->
            if (rangeStart(head) == 0) piecewise(data, most = 200_000)(head, out)
            else out.write("HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n".toByteArray())
        }
        val asked = java.util.Collections.synchronizedList(mutableListOf<Int>())
        val second = serveRequests { head, out -> asked += rangeStart(head); piecewise(data, data.size)(head, out) }
        val file = downloader().downloadWithFallbacks(sourceFor(data), dir, listOf(listOf(second.url)), listOf(first.url))
        assertTrue(data.contentEquals(file.readBytes()))
        assertEquals(listOf(200_000), asked)
    }

    @Test
    fun allProvidersAreAskedAgainAfterAShortOutage() {
        val data = fakePup(200_000)
        val calls = AtomicInteger()
        val direct = serve { out -> out.write("HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\nConnection: close\r\n\r\n".toByteArray()) }
        val relay = serve { out ->
            if (calls.incrementAndGet() > 1) ok(data)(out)
            else out.write("HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\nConnection: close\r\n\r\n".toByteArray())
        }
        val file = downloader().downloadWithFallbacks(sourceFor(data), dir, listOf(listOf(relay.url)), listOf(direct.url))
        assertTrue(data.contentEquals(file.readBytes()))
        assertEquals(2, direct.requests.get())
    }

    @Test
    fun aLastingOutageEndsWithAnErrorAndNoFiles() {
        val data = fakePup(1000)
        val dead = serve { out -> out.write("HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\nConnection: close\r\n\r\n".toByteArray()) }
        expectFailure(FirmwareDownloadException.Reason.NETWORK) {
            downloader().downloadWithFallbacks(sourceFor(data), dir, listOf(listOf(dead.url)), listOf(dead.url))
        }
        assertEquals(6, dead.requests.get())
        assertNoLeftovers()
    }

    @Test
    fun aLongerOutageIsWaitedForOnceSomethingHasArrived() {
        val data = fakePup(300_000)
        val calls = AtomicInteger()
        val server = serveRequests { head, out ->
            when (calls.incrementAndGet()) {
                1 -> piecewise(data, most = 100_000)(head, out)
                in 2..5 -> out.write("HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\nConnection: close\r\n\r\n".toByteArray())
                else -> piecewise(data, data.size)(head, out)
            }
        }
        val file = downloader().downloadWithFallbacks(sourceFor(data), dir, emptyList(), listOf(server.url))
        assertTrue(data.contentEquals(file.readBytes()))
        assertEquals(6, calls.get())
    }

    @Test
    fun aPageInsteadOfTheFileIsNoticedAtOnce() {
        val data = fakePup(5_000_000)
        val page = serve { out ->
            out.write("HTTP/1.1 200 OK\r\nContent-Length: 20\r\nConnection: close\r\n\r\n<html>sign in</html>".toByteArray())
        }
        expectFailure(FirmwareDownloadException.Reason.NOT_PUP) { downloader().download(sourceFor(data), dir, listOf(page.url)) }
        assertNoLeftovers()
    }

    @Test
    fun piecesThatDoNotFitTogetherAreDownloadedAgainInOneGo() {
        val data = fakePup(400_000)
        val wrong = fakePup(400_000, fill = 9)
        val calls = AtomicInteger()
        val server = serveRequests { head, out ->
            when (calls.incrementAndGet()) {
                1 -> piecewise(wrong, most = 100_000)(head, out)
                else -> piecewise(data, data.size)(head, out)
            }
        }
        val file = downloader().download(sourceFor(data), dir, listOf(server.url))
        assertTrue(data.contentEquals(file.readBytes()))
        assertEquals(3, calls.get())
    }

    @Test
    fun aFinishedFileIsNotDownloadedAgain() {
        val data = fakePup(100_000)
        File(dir, "TEST.PUP").writeBytes(data)
        val server = serve(ok(data))
        val file = downloader().download(sourceFor(data), dir, listOf(server.url))
        assertTrue(data.contentEquals(file.readBytes()))
        assertEquals(0, server.requests.get())
    }

    /** Like Android's connection: closing it from another thread ends the read (the desktop one waits for the read). */
    private class StuckConnection(private val size: Int) : java.net.HttpURLConnection(java.net.URL("http://stuck.invalid/")) {
        val reading = java.util.concurrent.CountDownLatch(1)
        private val closed = java.util.concurrent.CountDownLatch(1)
        override fun connect() = Unit
        override fun disconnect() = closed.countDown()
        override fun usingProxy() = false
        override fun getResponseCode() = 200
        override fun getContentLengthLong() = size.toLong()
        override fun getInputStream() = object : java.io.InputStream() {
            override fun read() = throw UnsupportedOperationException()
            override fun read(target: ByteArray, offset: Int, length: Int): Int {
                reading.countDown()
                closed.await()
                throw java.io.IOException("Socket closed")
            }
        }
    }

    @Test(timeout = 10_000)
    fun abortEndsAReadThatWaitsForTheNetwork() {
        val data = fakePup(200_000)
        val connection = StuckConnection(data.size)
        val downloader = FirmwareDownloader(openConnection = { connection }, sleep = {})
        thread(isDaemon = true) {
            connection.reading.await()
            downloader.abort()
        }
        expectFailure(FirmwareDownloadException.Reason.CANCELLED) { downloader.download(sourceFor(data), dir) }
        assertNoLeftovers()
    }

    @Test
    fun theRelayThatAnswersIsAskedBeforeTheOther() {
        FirmwareKind.entries.forEach { kind ->
            assertEquals(
                listOf(listOf(FirmwareSources.cloudflareRelayUrl(kind)), listOf(FirmwareSources.oracleRelayUrl(kind))),
                FirmwareSources.relayBranches(kind)
            )
        }
    }
}
