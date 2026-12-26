// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

package com.sbro.emucorev.core.downloads

import java.io.File
import java.io.RandomAccessFile
import javax.crypto.Cipher
import javax.crypto.spec.IvParameterSpec
import javax.crypto.spec.SecretKeySpec

/**
 * Reads a PS Vita package's icon (sce_sys/icon0.png) out of a package that may still be downloading: the
 * header, the item table and the icon's bytes are enough, they usually arrive in the first few hundred KiB.
 * The package layer is AES-128-CTR with the public PKG keys (the same ones the native installer uses,
 * packages/pkg.h); sce_sys files are not PFS-encrypted, so the item is the PNG itself.
 */
internal object PackageIconExtractor {
    private const val PKG_MAGIC = 0x7F504B47
    private const val HEADER_SIZE = 0xC0
    private const val EXT_KEY_TYPE_OFFSET = 0xE4
    private const val ENTRY_SIZE = 32
    private const val MAX_ICON_BYTES = 2L * 1024 * 1024
    private const val MAX_FILES = 65536
    private const val ICON_NAME = "sce_sys/icon0.png"

    // pkg_vita_2/3/4 of packages/pkg.h
    private val KEYS = mapOf(
        2 to hex("e31a70c9ce1dd72bf3c0622963f2eccb"),
        3 to hex("423aca3a2bd5649f9686abad6fd8801f"),
        4 to hex("af07fd59652527baf13389668b17d9ea"),
    )

    /** Writes the icon to [out] and returns true when the first [available] bytes of [pkg] contain it. */
    fun extract(pkg: File, available: Long, out: File): Boolean = runCatching {
        RandomAccessFile(pkg, "r").use { file -> extract(file, minOf(available, file.length()), out) }
    }.getOrDefault(false)

    private fun extract(file: RandomAccessFile, available: Long, out: File): Boolean {
        if (available < HEADER_SIZE + 0x40) return false
        val header = read(file, 0, 0x100)
        if (be32(header, 0) != PKG_MAGIC) return false
        val infoOffset = be32(header, 0x08).toLong() and 0xFFFFFFFFL
        val infoCount = be32(header, 0x0C)
        val fileCount = be32(header, 0x14)
        val dataOffset = be64(header, 0x20)
        val iv = header.copyOfRange(0x70, 0x80)
        val key = KEYS[be32(header, EXT_KEY_TYPE_OFFSET) and 7] ?: return false
        if (fileCount <= 0 || fileCount > MAX_FILES || infoCount <= 0 || infoCount > 64) return false

        // info record 13: offset of the item table inside the encrypted data
        var itemsOffset = -1L
        var cursor = infoOffset
        repeat(infoCount) {
            if (cursor + 12 > available) return false
            val record = read(file, cursor, 12)
            val type = be32(record, 0)
            val size = be32(record, 4).toLong() and 0xFFFFFFFFL
            if (type == 13) itemsOffset = be32(record, 8).toLong() and 0xFFFFFFFFL
            cursor += 8 + size
        }
        if (itemsOffset < 0) return false

        val mainKey = Cipher.getInstance("AES/ECB/NoPadding").run {
            init(Cipher.ENCRYPT_MODE, SecretKeySpec(key, "AES"))
            doFinal(iv)
        }
        val decrypt = { offset: Long, size: Int ->
            if (dataOffset + offset + size > available) null
            else {
                val aligned = offset - offset % 16
                val raw = read(file, dataOffset + aligned, (offset - aligned + size).toInt())
                val cipher = Cipher.getInstance("AES/CTR/NoPadding")
                cipher.init(Cipher.DECRYPT_MODE, SecretKeySpec(mainKey, "AES"), IvParameterSpec(counter(iv, aligned / 16)))
                cipher.doFinal(raw).copyOfRange((offset - aligned).toInt(), (offset - aligned).toInt() + size)
            }
        }

        val table = decrypt(itemsOffset, fileCount * ENTRY_SIZE) ?: return false
        for (i in 0 until fileCount) {
            val base = i * ENTRY_SIZE
            val nameOffset = be32(table, base).toLong() and 0xFFFFFFFFL
            val nameSize = be32(table, base + 4)
            val itemOffset = be64(table, base + 8)
            val itemSize = be64(table, base + 16)
            if (nameSize != ICON_NAME.length) continue
            val name = decrypt(nameOffset, nameSize) ?: return false
            if (String(name, Charsets.US_ASCII) != ICON_NAME) continue
            if (itemSize <= 8 || itemSize > MAX_ICON_BYTES) return false
            val png = decrypt(itemOffset, itemSize.toInt()) ?: return false
            if (png[0] != 0x89.toByte() || png[1] != 'P'.code.toByte() || png[2] != 'N'.code.toByte() || png[3] != 'G'.code.toByte()) return false
            out.parentFile?.mkdirs()
            val temp = File(out.parentFile, out.name + ".tmp")
            temp.writeBytes(png)
            return temp.renameTo(out) || run { temp.delete(); false }
        }
        return false
    }

    private fun counter(iv: ByteArray, blocks: Long): ByteArray {
        val counter = iv.copyOf()
        var carry = blocks
        for (i in 15 downTo 0) {
            if (carry == 0L) break
            val sum = (counter[i].toLong() and 0xFF) + (carry and 0xFF)
            counter[i] = sum.toByte()
            carry = (carry ushr 8) + (sum ushr 8)
        }
        return counter
    }

    private fun read(file: RandomAccessFile, offset: Long, size: Int): ByteArray {
        val buffer = ByteArray(size)
        file.seek(offset)
        file.readFully(buffer)
        return buffer
    }

    private fun be32(b: ByteArray, at: Int): Int =
        ((b[at].toInt() and 0xFF) shl 24) or ((b[at + 1].toInt() and 0xFF) shl 16) or
            ((b[at + 2].toInt() and 0xFF) shl 8) or (b[at + 3].toInt() and 0xFF)

    private fun be64(b: ByteArray, at: Int): Long =
        ((be32(b, at).toLong() and 0xFFFFFFFFL) shl 32) or (be32(b, at + 4).toLong() and 0xFFFFFFFFL)

    private fun hex(text: String): ByteArray = ByteArray(text.length / 2) { text.substring(it * 2, it * 2 + 2).toInt(16).toByte() }
}
