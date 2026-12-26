// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

package com.sbro.emucorev.tv

/**
 * A QR code for a link: byte mode, versions 1 to 6. Up to 106 bytes get medium error correction, up to 134 low.
 */
object QrCode {
    private class Version(val data: Int, val blocks: Int, val check: Int, val alignment: Int, val number: Int, val low: Boolean = false)

    /** Data bytes of the whole code, number of equal blocks, check bytes of a block, alignment position. */
    private val versions = listOf(
        Version(16, 1, 10, 0, 1), Version(28, 1, 16, 18, 2), Version(44, 1, 26, 22, 3),
        Version(64, 2, 18, 26, 4), Version(86, 2, 24, 30, 5), Version(108, 4, 16, 34, 6),
        Version(136, 2, 18, 34, 6, low = true)
    )

    /** Rows of modules, true where the code is dark, without the quiet zone around it. */
    fun encode(text: String): Array<BooleanArray> {
        val bytes = text.toByteArray(Charsets.UTF_8)
        val version = requireNotNull(versions.firstOrNull { bytes.size <= it.data - 2 }) { "Too long for a QR code: ${bytes.size} bytes" }
        return Matrix(17 + 4 * version.number, version).draw(codewords(bytes, version))
    }

    private fun codewords(bytes: ByteArray, version: Version): IntArray {
        val bits = ArrayList<Boolean>(version.data * 8)
        fun put(value: Int, count: Int) = (count - 1 downTo 0).forEach { bits += (value shr it) and 1 == 1 }
        put(0b0100, 4)
        put(bytes.size, 8)
        bytes.forEach { put(it.toInt() and 0xFF, 8) }
        repeat(minOf(4, version.data * 8 - bits.size)) { bits += false }
        while (bits.size % 8 != 0) bits += false
        val data = bits.chunked(8).mapTo(ArrayList()) { byte -> byte.fold(0) { sum, bit -> sum * 2 + if (bit) 1 else 0 } }
        var pad = 0xEC
        while (data.size < version.data) {
            data += pad
            pad = 0xEC + 0x11 - pad
        }
        val blocks = data.chunked(version.data / version.blocks)
        val checks = blocks.map { checkBytes(it, version.check) }
        val interleaved = blocks.first().indices.flatMap { i -> blocks.map { it[i] } } +
            (0 until version.check).flatMap { i -> checks.map { it[i] } }
        return interleaved.toIntArray()
    }

    private fun multiply(a: Int, b: Int): Int {
        var product = 0
        for (bit in 7 downTo 0) {
            product = (product shl 1) xor (if (product and 0x80 != 0) 0x11D else 0)
            if ((b shr bit) and 1 == 1) product = product xor a
        }
        return product and 0xFF
    }

    private fun checkBytes(data: List<Int>, count: Int): IntArray {
        // The generator polynomial, highest power left out.
        val generator = IntArray(count).also { it[count - 1] = 1 }
        var root = 1
        repeat(count) {
            for (i in 0 until count) {
                generator[i] = multiply(generator[i], root) xor (if (i + 1 < count) generator[i + 1] else 0)
            }
            root = multiply(root, 2)
        }
        val rest = IntArray(count)
        data.forEach { byte ->
            val factor = byte xor rest[0]
            for (i in 0 until count) rest[i] = (if (i + 1 < count) rest[i + 1] else 0) xor multiply(generator[i], factor)
        }
        return rest
    }

    private class Matrix(val size: Int, private val version: Version) {
        private val dark = Array(size) { BooleanArray(size) }
        private val fixed = Array(size) { BooleanArray(size) }

        fun draw(codewords: IntArray): Array<BooleanArray> {
            for (i in 0 until size) {
                set(6, i, i % 2 == 0)
                set(i, 6, i % 2 == 0)
            }
            finder(3, 3)
            finder(size - 4, 3)
            finder(3, size - 4)
            val alignment = version.alignment
            if (alignment > 0) for (y in -2..2) for (x in -2..2) set(alignment + x, alignment + y, maxOf(abs(x), abs(y)) != 1)
            format(0)
            place(codewords)
            val best = (0..7).minBy { mask ->
                apply(mask)
                format(mask)
                penalty().also { apply(mask) }
            }
            apply(best)
            format(best)
            return dark
        }

        private fun abs(value: Int) = if (value < 0) -value else value

        private fun set(x: Int, y: Int, value: Boolean) {
            dark[y][x] = value
            fixed[y][x] = true
        }

        private fun finder(cx: Int, cy: Int) {
            for (y in -4..4) for (x in -4..4) {
                if (cx + x !in 0 until size || cy + y !in 0 until size) continue
                val ring = maxOf(abs(x), abs(y))
                set(cx + x, cy + y, ring != 2 && ring != 4)
            }
        }

        private fun format(mask: Int) {
            // Medium error correction is 00 before the three bits of the mask, low is 01.
            val data = if (version.low) 8 or mask else mask
            var rest = data
            repeat(10) { rest = (rest shl 1) xor ((rest shr 9) * 0x537) }
            val bits = ((data shl 10) or rest) xor 0x5412
            fun bit(i: Int) = (bits shr i) and 1 == 1
            for (i in 0..5) set(8, i, bit(i))
            set(8, 7, bit(6))
            set(8, 8, bit(7))
            set(7, 8, bit(8))
            for (i in 9..14) set(14 - i, 8, bit(i))
            for (i in 0..7) set(size - 1 - i, 8, bit(i))
            for (i in 8..14) set(8, size - 15 + i, bit(i))
            set(8, size - 8, true)
        }

        private fun place(codewords: IntArray) {
            var index = 0
            var right = size - 1
            while (right >= 1) {
                if (right == 6) right = 5
                for (step in 0 until size) for (side in 0..1) {
                    val x = right - side
                    val y = if ((right + 1) and 2 == 0) size - 1 - step else step
                    if (!fixed[y][x] && index < codewords.size * 8) {
                        dark[y][x] = (codewords[index / 8] shr (7 - index % 8)) and 1 == 1
                        index++
                    }
                }
                right -= 2
            }
        }

        private fun apply(mask: Int) {
            for (y in 0 until size) for (x in 0 until size) {
                val flip = when (mask) {
                    0 -> (x + y) % 2
                    1 -> y % 2
                    2 -> x % 3
                    3 -> (x + y) % 3
                    4 -> (x / 3 + y / 2) % 2
                    5 -> x * y % 2 + x * y % 3
                    6 -> (x * y % 2 + x * y % 3) % 2
                    else -> ((x + y) % 2 + x * y % 3) % 2
                } == 0
                if (flip && !fixed[y][x]) dark[y][x] = !dark[y][x]
            }
        }

        private fun penalty(): Int {
            var score = 0
            val columns = Array(size) { x -> BooleanArray(size) { y -> dark[y][x] } }
            (dark + columns).forEach { line ->
                var run = 1
                for (i in 1..size) {
                    if (i < size && line[i] == line[i - 1]) {
                        run++
                    } else {
                        if (run >= 5) score += run - 2
                        run = 1
                    }
                }
                val text = line.joinToString("") { if (it) "1" else "0" }
                listOf("10111010000", "00001011101").forEach { pattern ->
                    score += 40 * text.windowed(pattern.length).count { it == pattern }
                }
            }
            for (y in 0 until size - 1) for (x in 0 until size - 1) {
                if (dark[y][x] == dark[y][x + 1] && dark[y][x] == dark[y + 1][x] && dark[y][x] == dark[y + 1][x + 1]) score += 3
            }
            val share = dark.sumOf { row -> row.count { it } } * 100 / (size * size)
            return score + abs(share - 50) / 5 * 10
        }
    }
}
