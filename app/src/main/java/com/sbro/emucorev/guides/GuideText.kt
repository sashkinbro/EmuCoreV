// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.guides

import java.nio.ByteBuffer
import java.nio.charset.Charset
import java.nio.charset.CodingErrorAction

/** Turns the bytes of a walkthrough into lines. Such files are often older than UTF-8. */
internal object GuideText {
    /** The encodings to choose from by hand, when the automatic choice is wrong. */
    val CHARSETS: List<String> = listOf(
        "UTF-8", "windows-1251", "KOI8-R", "IBM866", "windows-1252", "windows-1250", "windows-1254", "windows-1256",
        "Shift_JIS", "EUC-JP", "GBK", "Big5", "EUC-KR"
    ).filter { runCatching { Charset.isSupported(it) }.getOrDefault(false) }

    /** [language] is the app's: Chinese and Korean files cannot be told apart without a hint. */
    fun detect(bytes: ByteArray, language: String): Charset {
        when {
            bytes.startsWith(0xEF, 0xBB, 0xBF) -> return Charsets.UTF_8
            bytes.startsWith(0xFF, 0xFE) -> return Charsets.UTF_16LE
            bytes.startsWith(0xFE, 0xFF) -> return Charsets.UTF_16BE
        }
        val sample = bytes.copyOf(minOf(bytes.size, SAMPLE))
        if (decodes(sample, Charsets.UTF_8, cut = bytes.size > SAMPLE)) return Charsets.UTF_8
        val high = sample.count { it < 0 }
        for (name in listOf("Shift_JIS", "EUC-JP")) {
            val text = decode(sample, charset(name) ?: continue)
            val kana = text.count { it in '\u3041'..'\u30FE' }
            if (kana * 8 > high && text.count { it == REPLACEMENT } * 50 <= high) return charset(name)!!
        }
        // Whole words of Cyrillic are nothing but high bytes; other alphabets have them here and there.
        val cyrillic = listOf("windows-1251", "KOI8-R", "IBM866").mapNotNull(::charset).maxByOrNull { russian(decode(sample, it)) }
        if (cyrillic != null && language !in EAST_ASIA) {
            val text = decode(sample, cyrillic)
            if (text.count { it in '\u0400'..'\u04FF' } * 10 > high * 8 && longWords(sample) && russian(text) * 100 > high * 35) return cyrillic
        }
        val byLanguage = when (language) {
            "zh" -> "GBK"
            "ko" -> "EUC-KR"
            "ja" -> "Shift_JIS"
            "cs", "pl" -> "windows-1250"
            "tr" -> "windows-1254"
            "ar", "fa" -> "windows-1256"
            "ru", "uk" -> if (longWords(sample)) "windows-1251" else "windows-1252"
            else -> "windows-1252"
        }
        return charset(byLanguage) ?: Charsets.ISO_8859_1
    }

    fun decode(bytes: ByteArray, charset: Charset): String =
        charset.newDecoder().onMalformedInput(CodingErrorAction.REPLACE).onUnmappableCharacter(CodingErrorAction.REPLACE)
            .decode(ByteBuffer.wrap(bytes)).toString().removePrefix("\uFEFF")

    /** Lines without what a text view cannot show: tabs become spaces up to the next stop, control characters go. */
    fun lines(text: String): List<String> = text.replace("\r\n", "\n").replace('\r', '\n').split('\n').map(::cleanLine).flatMap(::pieces)
        .dropLastWhile { it.isEmpty() }

    /** A whole book in one line would be laid out at once and never appear. */
    private fun pieces(line: String): List<String> {
        if (line.length <= MAX_LINE) return listOf(line)
        val out = ArrayList<String>()
        var from = 0
        while (line.length - from > MAX_LINE) {
            val space = line.lastIndexOf(' ', from + MAX_LINE)
            val to = if (space > from) space + 1 else from + MAX_LINE
            out += line.substring(from, to)
            from = to
        }
        return out + line.substring(from)
    }

    private fun cleanLine(line: String): String {
        if (line.none { it < ' ' || it == '\u007F' }) return line.trimEnd()
        val out = StringBuilder(line.length + 16)
        for (c in line) when {
            c == '\t' -> do out.append(' ') while (out.length % TAB != 0)
            c < ' ' || c == '\u007F' -> Unit
            else -> out.append(c)
        }
        return out.trimEnd().toString()
    }

    /** The text of a saved web page. A walkthrough in one is mostly preformatted, and its spaces are the drawing. */
    fun fromHtml(html: String, plain: (String) -> String): String {
        val pre = PRE.findAll(html).map { it.groupValues[1] }.toList()
        if (pre.sumOf { it.length } * 3 < html.length) return plain(STYLE.replace(html, ""))
        return pre.joinToString("\n\n") { part ->
            ENTITY.replace(TAG.replace(BREAK.replace(part, "\n"), "")) { entity(it.groupValues[1]) ?: it.value }
        }
    }

    private fun entity(name: String): String? = when (name.lowercase()) {
        "amp" -> "&"
        "lt" -> "<"
        "gt" -> ">"
        "quot" -> "\""
        "apos" -> "'"
        "nbsp" -> " "
        else -> {
            val code = if (name.startsWith("#x", ignoreCase = true)) name.drop(2).toIntOrNull(16)
            else if (name.startsWith("#")) name.drop(1).toIntOrNull() else null
            code?.takeIf(Character::isValidCodePoint)?.let { String(Character.toChars(it)) }
        }
    }

    /** How many characters most lines have at most: a walkthrough drawn for 79 columns should fit without wrapping. */
    fun columns(lines: List<String>): Int {
        val lengths = lines.filter { it.isNotEmpty() }.map(::width).sorted()
        if (lengths.isEmpty()) return MIN_COLUMNS
        val usual = lengths[(lengths.size - 1) * 97 / 100]
        // Text without line breaks has a line for every paragraph; that says nothing about its width.
        return if (usual > MAX_COLUMNS) TEXT_COLUMNS else usual.coerceAtLeast(MIN_COLUMNS)
    }

    /** In columns; Chinese and Japanese characters take two. */
    private fun width(line: String): Int = line.length + line.count { it >= '\u2E80' && it < '\uD800' || it in '\uFF00'..'\uFF60' }

    /** Whether the file has its lines broken by hand, so that its spaces mean something. */
    fun preformatted(lines: List<String>): Boolean = columns(lines) != TEXT_COLUMNS || lines.any { "   " in it.trim() }

    private fun decodes(bytes: ByteArray, charset: Charset, cut: Boolean): Boolean {
        // The end of a sample may cut a character in two.
        for (end in bytes.size downTo (if (cut) bytes.size - 3 else bytes.size).coerceAtLeast(0)) {
            val ok = runCatching {
                charset.newDecoder().onMalformedInput(CodingErrorAction.REPORT).onUnmappableCharacter(CodingErrorAction.REPORT)
                    .decode(ByteBuffer.wrap(bytes, 0, end))
            }.isSuccess
            if (ok) return true
        }
        return false
    }

    /** The most frequent small letters; the wrong Cyrillic encoding turns them into capitals or signs. */
    private fun russian(text: String): Int = text.count { it in FREQUENT }

    private fun longWords(bytes: ByteArray): Boolean {
        var run = 0
        var long = 0
        var words = 0
        for (b in bytes) {
            if (b < 0) run++ else {
                if (run > 0) words++
                if (run >= 3) long++
                run = 0
            }
        }
        if (run > 0) words++
        if (run >= 3) long++
        return words > 0 && long * 3 > words
    }

    private fun charset(name: String): Charset? = runCatching { Charset.forName(name) }.getOrNull()

    private fun ByteArray.startsWith(vararg values: Int): Boolean =
        size >= values.size && values.indices.all { this[it] == values[it].toByte() }

    private val EAST_ASIA = setOf("zh", "ko", "ja")
    private const val FREQUENT = "оеаинтсрвлкмдпуяыіз"
    private const val REPLACEMENT = '\uFFFD'
    private const val SAMPLE = 64 * 1024
    private const val TAB = 8
    private const val MAX_LINE = 4000
    private const val MIN_COLUMNS = 40
    private const val MAX_COLUMNS = 110
    private const val TEXT_COLUMNS = 72
    private val PRE = Regex("<pre[^>]*>(.*?)</pre>", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
    private val STYLE = Regex("<(script|style|head)[^>]*>.*?</\\1>", setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL))
    private val BREAK = Regex("<br\\s*/?>", RegexOption.IGNORE_CASE)
    private val TAG = Regex("<[^>]+>")
    private val ENTITY = Regex("&(#?\\w+);")
}
