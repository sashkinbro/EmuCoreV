package com.sbro.emucorev.guides

import java.nio.charset.Charset
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class GuideTextTest {
    private val russian = "Глава первая. После разговора со стражником идите на север, откройте сундук и возьмите ключ.\n" +
        "Затем вернитесь в деревню и поговорите со старостой о пропавшем торговце.\n"
    private val japanese = "はじめに。このゲームのこうりゃくほうほうをせつめいします。まずは北の町へ行って、王様と話してください。\n"

    private fun detected(text: String, charset: String, language: String = "en") =
        GuideText.decode(text.toByteArray(Charset.forName(charset)), GuideText.detect(text.toByteArray(Charset.forName(charset)), language))

    @Test
    fun oldEncodingsAreRecognised() {
        listOf("UTF-8", "windows-1251", "KOI8-R", "IBM866").forEach { assertEquals(it, russian, detected(russian, it)) }
        listOf("UTF-8", "Shift_JIS", "EUC-JP").forEach { assertEquals(it, japanese, detected(japanese, it)) }
        val french = "Après le château, allez à la forêt et prenez l'épée.\n"
        assertEquals(french, detected(french, "windows-1252"))
        val chinese = "从村庄出发，向北走到城堡，打开宝箱拿到钥匙。\n"
        assertEquals(chinese, detected(chinese, "GBK", "zh"))
    }

    @Test
    fun byteOrderMarksAreNotShown() {
        val bytes = byteArrayOf(0xFF.toByte(), 0xFE.toByte()) + "Boss".toByteArray(Charsets.UTF_16LE)
        assertEquals("Boss", GuideText.decode(bytes, GuideText.detect(bytes, "en")))
    }

    @Test
    fun linesKeepTheirDrawing() {
        assertEquals(listOf("a       b", "", "+--+"), GuideText.lines("a\tb\r\n\r\n+--+  \r\n\r\n"))
        assertEquals(79, GuideText.columns(List(50) { "=".repeat(79) }))
    }

    @Test
    fun endlessLinesAreCutAtSpacesWithoutLosingText() {
        val text = "word ".repeat(5000).trim()
        val lines = GuideText.lines(text)
        assertTrue(lines.size > 1 && lines.all { it.length <= 4001 })
        assertEquals(text, lines.joinToString(""))
        assertFalse(GuideText.preformatted(listOf("word ".repeat(200).trim())))
    }

    @Test
    fun savedPagesGiveTheirPreformattedText() {
        assertEquals("Map:\n  [ ]--[&]", GuideText.fromHtml("<html><pre>Map:<br>  [ ]--[&amp;]</pre></html>") { "plain" })
        assertEquals("plain", GuideText.fromHtml("<html><p>${"text ".repeat(50)}</p></html>") { "plain" })
    }

    @Test
    fun filesAreKnownByTheirContent() {
        assertEquals(Guide.Kind.PDF, GuideStore.kindOf("guide", "%PDF-1.4".toByteArray()))
        assertEquals(Guide.Kind.HTML, GuideStore.kindOf("guide.txt", "<HTML><body>".toByteArray()))
        assertEquals(Guide.Kind.TEXT, GuideStore.kindOf("guide.faq", "1. Start".toByteArray()))
        assertNull(GuideStore.kindOf("guide.txt", byteArrayOf(1, 0, 2)))
        assertNull(GuideStore.kindOf("guide.docx", "PK\u0003\u0004".toByteArray()))
    }
}
