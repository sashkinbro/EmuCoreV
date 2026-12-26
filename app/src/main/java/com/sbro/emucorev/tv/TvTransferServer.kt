// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.tv

import android.util.Log
import java.io.BufferedInputStream
import java.io.BufferedOutputStream
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.net.Inet4Address
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.net.URLDecoder
import java.net.URLEncoder
import java.security.MessageDigest
import java.security.SecureRandom
import java.util.Collections
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger
import org.json.JSONArray
import org.json.JSONObject

/**
 * Receives files from a phone or a computer in the same network, for TVs that have no way to choose a file.
 * A browser there opens the page this server gives out and sends the files; nothing else is reachable.
 *
 * It runs only while the transfer screen is open and only on the local address. Everything except the empty
 * page needs the code shown on the TV, which changes with every start; after a few wrong codes it stops.
 */
class TvTransferServer(
    private val address: InetAddress,
    private val store: TvTransferStore,
    private val folder: File,
    private val page: () -> String,
    private val listener: Listener
) {
    interface Listener {
        fun onProgress(name: String, received: Long, total: Long)
        fun onReceived(file: File)
        fun onStopped()
    }

    val pin: String = SecureRandom().let { random -> (1..PIN_DIGITS).joinToString("") { random.nextInt(10).toString() } }
    private val socket = ServerSocket()
    private val workers = Executors.newFixedThreadPool(MAX_CONNECTIONS)
    private val connections = Collections.synchronizedSet(HashSet<Socket>())
    private val wrongPins = AtomicInteger()

    val host: String get() = "${address.hostAddress}:${socket.localPort}"

    /** The code goes after #, which a browser keeps to itself: the page reads it, the network never sees it. */
    val link: String get() = "http://$host/#$pin"

    fun start() {
        socket.reuseAddress = true
        val bound = PORTS.any { port -> runCatching { socket.bind(InetSocketAddress(address, port)) }.isSuccess }
        if (!bound) throw IOException("No free port")
        Thread(::accept, "tv-transfer").apply { isDaemon = true }.start()
    }

    fun stop() {
        runCatching { socket.close() }
        synchronized(connections) { connections.toList() }.forEach { runCatching { it.close() } }
        workers.shutdownNow()
        workers.awaitTermination(1, TimeUnit.SECONDS)
    }

    private fun accept() {
        while (!socket.isClosed) {
            val connection = try {
                socket.accept()
            } catch (_: IOException) {
                break
            }
            connections += connection
            val taken = runCatching { workers.execute { serve(connection) } }.isSuccess
            if (!taken) close(connection)
        }
    }

    private fun close(connection: Socket) {
        connections -= connection
        runCatching { connection.close() }
    }

    private fun serve(connection: Socket) {
        try {
            connection.soTimeout = TIMEOUT_MS
            connection.tcpNoDelay = true
            val input = BufferedInputStream(connection.getInputStream(), 64 * 1024)
            val output = BufferedOutputStream(connection.getOutputStream(), 64 * 1024)
            val request = Request.read(input) ?: return
            answer(request, input, output)
            output.flush()
        } catch (error: IOException) {
            Log.d(TAG, "Connection ended: ${error.message}")
        } catch (error: RuntimeException) {
            Log.w(TAG, "Request failed", error)
        } finally {
            close(connection)
        }
    }

    private fun answer(request: Request, input: InputStream, output: OutputStream) {
        if (request.method == "GET" && request.path == "/") return send(output, 200, "text/html; charset=utf-8", page().toByteArray())
        if (!request.path.startsWith("/api/")) return send(output, 404)
        if (!pinMatches(request)) {
            // Slow enough to make guessing pointless, and it ends altogether after a few tries.
            Thread.sleep(WRONG_PIN_DELAY_MS)
            send(output, 403)
            output.flush()
            if (wrongPins.incrementAndGet() >= MAX_WRONG_PINS) {
                runCatching { socket.close() }
                listener.onStopped()
            }
            return
        }
        when (request.method to request.path) {
            "GET" to "/api/files" -> send(output, 200, JSON, fileList().toByteArray())
            "GET" to "/api/received" -> {
                val received = store.received(request.query["name"].orEmpty()) ?: return send(output, 400)
                send(output, 200, JSON, JSONObject().put("received", received).toString().toByteArray())
            }
            "PUT" to "/api/upload" -> upload(request, input, output)
            "GET" to "/api/file" -> download(request, output)
            else -> send(output, 404)
        }
    }

    private fun pinMatches(request: Request): Boolean {
        // A download link cannot carry a header, so there the code is in the address.
        val given = request.headers["x-pin"] ?: request.query["pin"] ?: return false
        return MessageDigest.isEqual(given.toByteArray(), pin.toByteArray())
    }

    private fun upload(request: Request, input: InputStream, output: OutputStream) {
        val name = request.query["name"].orEmpty()
        val length = request.headers["content-length"]?.toLongOrNull() ?: return send(output, 411)
        val offset = request.query["offset"]?.toLongOrNull() ?: 0L
        val total = request.query["total"]?.toLongOrNull() ?: length
        val label = name.substringAfterLast('/')
        val result = store.write(name, offset, length, total, input) { listener.onProgress(label, it, total) }
        val (status, received) = when (result) {
            is TvTransferStore.Result.Done -> 200 to total
            is TvTransferStore.Result.Partial -> 200 to result.received
            is TvTransferStore.Result.WrongOffset -> 409 to result.received
            TvTransferStore.Result.NoSpace -> 507 to 0L
            TvTransferStore.Result.BadName -> 400 to 0L
        }
        if (result is TvTransferStore.Result.Done) listener.onReceived(result.file)
        send(output, status, JSON, JSONObject().put("received", received).toString().toByteArray())
    }

    private fun files(): List<File> = folder.listFiles().orEmpty()
        .filter { it.isFile && !it.name.endsWith(TvTransferStore.PART_SUFFIX) }
        .sortedBy { it.name.lowercase() }

    private fun fileList(): String = JSONObject()
        .put("free", folder.usableSpace)
        .put("files", JSONArray(files().map { JSONObject().put("name", it.name).put("size", it.length()) }))
        .toString()

    private fun download(request: Request, output: OutputStream) {
        val file = files().firstOrNull { it.name == request.query["name"] } ?: return send(output, 404)
        val name = URLEncoder.encode(file.name, "UTF-8").replace("+", "%20")
        file.inputStream().use { source ->
            head(output, 200, "application/octet-stream", file.length(), "Content-Disposition: attachment; filename*=UTF-8''$name")
            source.copyTo(output, 64 * 1024)
        }
    }

    private fun send(output: OutputStream, status: Int, type: String = "text/plain", body: ByteArray = ByteArray(0)) {
        head(output, status, type, body.size.toLong())
        output.write(body)
    }

    private fun head(output: OutputStream, status: Int, type: String, length: Long, extra: String? = null) {
        val lines = listOfNotNull(
            "HTTP/1.1 $status ${REASONS[status] ?: "Error"}",
            "Content-Type: $type",
            "Content-Length: $length",
            "Connection: close",
            "Cache-Control: no-store",
            "X-Content-Type-Options: nosniff",
            "Referrer-Policy: no-referrer",
            "Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; " +
                "connect-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'",
            extra
        )
        output.write((lines.joinToString("\r\n") + "\r\n\r\n").toByteArray(Charsets.ISO_8859_1))
    }

    internal class Request(
        val method: String,
        val path: String,
        val query: Map<String, String>,
        val headers: Map<String, String>
    ) {
        companion object {
            /** Null for anything that is not a plain HTTP request of a sensible size. */
            fun read(input: InputStream): Request? {
                var left = MAX_HEAD_BYTES
                fun line(): String? {
                    val text = StringBuilder()
                    while (left-- > 0) {
                        when (val byte = input.read()) {
                            -1 -> return null
                            '\n'.code -> return text.toString().removeSuffix("\r")
                            else -> text.append(byte.toChar())
                        }
                    }
                    return null
                }
                val first = line()?.split(' ')?.takeIf { it.size == 3 && it[2].startsWith("HTTP/1.") } ?: return null
                val headers = HashMap<String, String>()
                while (true) {
                    val header = line() ?: return null
                    if (header.isEmpty()) break
                    headers[header.substringBefore(':').trim().lowercase()] = header.substringAfter(':', "").trim()
                }
                val query = first[1].substringAfter('?', "").split('&').filter { it.isNotEmpty() }.associate { pair ->
                    decode(pair.substringBefore('=')) to decode(pair.substringAfter('=', ""))
                }
                return Request(first[0], first[1].substringBefore('?'), query, headers)
            }

            private fun decode(text: String): String =
                runCatching { URLDecoder.decode(text, "UTF-8") }.getOrDefault("")
        }
    }

    companion object {
        private const val TAG = "TvTransferServer"
        private const val JSON = "application/json"
        private const val PIN_DIGITS = 6
        private const val MAX_WRONG_PINS = 10
        private const val WRONG_PIN_DELAY_MS = 700L
        private const val MAX_CONNECTIONS = 6
        private const val MAX_HEAD_BYTES = 16 * 1024
        private const val TIMEOUT_MS = 30_000

        /** Ports that are easy to type; any free one (0) if all are taken. */
        private val PORTS = listOf(8080, 8088, 8181, 8888, 0)
        private val REASONS = mapOf(
            200 to "OK", 400 to "Bad Request", 403 to "Forbidden", 404 to "Not Found",
            409 to "Conflict", 411 to "Length Required", 507 to "Insufficient Storage"
        )

        /** The TV's own address in the home network, or null when it is not in one. */
        fun localAddress(candidates: Sequence<InetAddress>): InetAddress? =
            candidates.filterIsInstance<Inet4Address>().firstOrNull { !it.isLoopbackAddress && !it.isLinkLocalAddress }
    }
}
