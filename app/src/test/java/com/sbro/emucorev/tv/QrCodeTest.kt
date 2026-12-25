package com.sbro.emucorev.tv

import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

/** Reads the codes back the way a camera does, down to the error correction. */
class QrCodeTest {
    @Test
    fun codesOfEverySizeReadBack() {
        for (length in 1..134) {
            val text = "http://192.168.100.200:8080/#123456?".repeat(4).take(length)
            assertEquals(text, read(QrCode.encode(text)))
        }
        assertEquals("Збереження 日本語", read(QrCode.encode("Збереження 日本語")))
    }

    @Test
    fun aTextThatDoesNotFitIsRefused() {
        assertThrows(IllegalArgumentException::class.java) { QrCode.encode("a".repeat(135)) }
    }

    /** Version, blocks, check bytes of a block, bytes of data. */
    private class Layout(val blocks: Int, val check: Int, val data: Int)

    private fun read(code: Array<BooleanArray>): String {
        val size = code.size
        val version = (size - 17) / 4
        val first = (0..5).map { code[it][8] } + code[7][8] + code[8][8] + code[8][7] + (9..14).map { code[8][14 - it] }
        val second = (0..7).map { code[8][size - 1 - it] } + (8..14).map { code[size - 15 + it][8] }
        assertEquals("both copies of the format", first, second)
        val format = first.foldIndexed(0) { i, sum, bit -> if (bit) sum or (1 shl i) else sum } xor 0x5412
        var rest = format
        for (i in 14 downTo 10) if ((rest shr i) and 1 == 1) rest = rest xor (0x537 shl (i - 10))
        assertEquals("the format's own check", 0, rest)
        val low = when (format shr 13) {
            0 -> false
            1 -> true
            else -> error("unexpected error correction level")
        }
        val layout = when (version) {
            1 -> Layout(1, 10, 16)
            2 -> Layout(1, 16, 28)
            3 -> Layout(1, 26, 44)
            4 -> Layout(2, 18, 64)
            5 -> Layout(2, 24, 86)
            else -> if (low) Layout(2, 18, 136) else Layout(4, 16, 108)
        }
        val bits = bits(code, version, (format shr 10) and 7)
        val bytes = bits.chunked(8).filter { it.size == 8 }.map { byte -> byte.fold(0) { sum, bit -> sum * 2 + if (bit) 1 else 0 } }
        val inBlock = layout.data / layout.blocks
        val data = (0 until layout.blocks).flatMap { block ->
            val words = (0 until inBlock).map { bytes[it * layout.blocks + block] } +
                (0 until layout.check).map { bytes[layout.data + it * layout.blocks + block] }
            for (power in 0 until layout.check) {
                val root = (0 until power).fold(1) { value, _ -> times(value, 2) }
                val left = words.fold(0) { sum, word -> times(sum, root) xor word }
                assertEquals("check byte $power", 0, left)
            }
            words.take(inBlock)
        }
        assertEquals("byte mode", 4, data[0] shr 4)
        fun shifted(i: Int) = ((data[i] and 15) shl 4) or (data[i + 1] shr 4)
        return ByteArray(shifted(0)) { shifted(it + 1).toByte() }.toString(Charsets.UTF_8)
    }

    private fun bits(code: Array<BooleanArray>, version: Int, mask: Int): List<Boolean> {
        val size = code.size
        val centre = if (version == 1) -10 else size - 7
        fun fixed(x: Int, y: Int) = x == 6 || y == 6 || x <= 8 && y <= 8 || x >= size - 8 && y <= 8 || x <= 8 && y >= size - 8 ||
            x in centre - 2..centre + 2 && y in centre - 2..centre + 2
        fun flipped(x: Int, y: Int) = when (mask) {
            0 -> (x + y) % 2 == 0
            1 -> y % 2 == 0
            2 -> x % 3 == 0
            3 -> (x + y) % 3 == 0
            4 -> (x / 3 + y / 2) % 2 == 0
            5 -> x * y % 2 + x * y % 3 == 0
            6 -> (x * y % 2 + x * y % 3) % 2 == 0
            else -> ((x + y) % 2 + x * y % 3) % 2 == 0
        }
        val bits = ArrayList<Boolean>()
        var up = true
        for (right in (size - 1 downTo 1 step 2).map { if (it <= 6) it - 1 else it }.filter { it > 0 }) {
            for (y in if (up) size - 1 downTo 0 else 0 until size) for (x in listOf(right, right - 1)) {
                if (!fixed(x, y)) bits += code[y][x] != flipped(x, y)
            }
            up = !up
        }
        assertTrue(bits.size >= 208)
        return bits
    }

    private fun times(a: Int, b: Int): Int {
        var product = 0
        for (bit in 0..7) if ((b shr bit) and 1 == 1) product = product xor (a shl bit)
        for (bit in 14 downTo 8) if ((product shr bit) and 1 == 1) product = product xor (0x11D shl (bit - 8))
        return product
    }
}
