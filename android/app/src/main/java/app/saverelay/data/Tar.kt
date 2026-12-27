package app.saverelay.data

import java.io.ByteArrayOutputStream
import java.security.MessageDigest

/** Minimal ustar reader/writer, byte-compatible with the Wii U app and the hub. */
object Tar {
    data class Entry(val path: String, val data: ByteArray)

    fun write(entries: List<Entry>): ByteArray {
        val out = ByteArrayOutputStream()
        for (e in entries) {
            out.write(header(e.path, e.data.size.toLong()))
            out.write(e.data)
            val pad = (512 - e.data.size % 512) % 512
            out.write(ByteArray(pad))
        }
        out.write(ByteArray(1024))
        return out.toByteArray()
    }

    private fun header(path: String, size: Long): ByteArray {
        val h = ByteArray(512)
        val bytes = path.toByteArray(Charsets.UTF_8)
        if (bytes.size < 100) {
            bytes.copyInto(h, 0)
        } else {
            val idx = (0 until bytes.size).lastOrNull { bytes[it] == '/'.code.toByte() && it <= 155 && bytes.size - it - 1 < 100 }
                ?: throw IllegalArgumentException("path too long: $path")
            bytes.copyInto(h, 345, 0, idx)
            bytes.copyInto(h, 0, idx + 1, bytes.size)
        }
        octal(h, 100, 8, 420)        // 0644
        octal(h, 108, 8, 0)
        octal(h, 116, 8, 0)
        octal(h, 124, 12, size)
        octal(h, 136, 12, 0)
        h[156] = '0'.code.toByte()
        "ustar\u0000".toByteArray().copyInto(h, 257)
        "00".toByteArray().copyInto(h, 263)
        for (i in 148 until 156) h[i] = ' '.code.toByte()
        val sum = h.sumOf { it.toInt() and 0xFF }
        val cs = String.format("%06o", sum).toByteArray()
        cs.copyInto(h, 148)
        h[154] = 0
        h[155] = ' '.code.toByte()
        return h
    }

    private fun octal(h: ByteArray, off: Int, width: Int, v: Long) {
        val s = java.lang.Long.toOctalString(v).padStart(width - 1, '0')
        s.toByteArray().copyInto(h, off)
        h[off + width - 1] = 0
    }

    fun read(data: ByteArray): List<Entry> {
        val out = ArrayList<Entry>()
        var off = 0
        while (off + 512 <= data.size) {
            if ((0 until 512).all { data[off + it].toInt() == 0 }) break
            val name = cstr(data, off, 100)
            val magic = cstr(data, off + 257, 5)
            val prefix = if (magic == "ustar") cstr(data, off + 345, 155) else ""
            val path = if (prefix.isNotEmpty()) "$prefix/$name" else name
            val size = parseOctal(data, off + 124, 12)
            val type = data[off + 156].toInt().toChar()
            off += 512
            require(off + size <= data.size) { "tar truncated" }
            if (type == '0' || type == '\u0000' || type == '7') {
                out.add(Entry(path.trimStart('.', '/'), data.copyOfRange(off, off + size.toInt())))
            }
            off += ((size + 511) / 512 * 512).toInt()
        }
        return out
    }

    private fun cstr(b: ByteArray, off: Int, n: Int): String {
        var end = off
        while (end < off + n && b[end].toInt() != 0) end++
        return String(b, off, end - off, Charsets.UTF_8)
    }

    private fun parseOctal(b: ByteArray, off: Int, n: Int): Long {
        var v = 0L
        for (i in off until off + n) {
            val c = b[i].toInt()
            if (c == 0) break
            if (c == ' '.code) continue
            if (c < '0'.code || c > '7'.code) break
            v = v * 8 + (c - '0'.code)
        }
        return v
    }
}

/**
 * Fingerprint of a save's contents. Identical algorithm in the hub, the Wii U app and here:
 * Wii U saves only count files under user/ (with the account folder replaced by "*").
 */
object SaveHash {
    private val account = Regex("^user/8[0-9a-fA-F]{7}(/.*)$")

    fun of(entries: List<Tar.Entry>, platform: String): String {
        val list = entries.mapNotNull { e ->
            var p = e.path
            // RetroArch per-core folders and GameCube memory card folders (region, card A/B) don't matter
            if (platform == "retroarch" || platform == "gc") p = p.substringAfterLast('/')
            if (platform == "wiiu") {
                if (!p.startsWith("user/")) return@mapNotNull null
                account.find(p)?.let { p = "user/*" + it.groupValues[1] }
            }
            p.toByteArray(Charsets.UTF_8) to e.data
        }.sortedWith { a, b -> compareBytes(a.first, b.first) }
        val md = MessageDigest.getInstance("SHA-1")
        for ((p, d) in list) {
            md.update(p); md.update(0.toByte())
            md.update(d); md.update(0.toByte())
        }
        return md.digest().joinToString("") { "%02x".format(it) }
    }

    private fun compareBytes(a: ByteArray, b: ByteArray): Int {
        for (i in 0 until minOf(a.size, b.size)) {
            val x = a[i].toInt() and 0xFF
            val y = b[i].toInt() and 0xFF
            if (x != y) return x - y
        }
        return a.size - b.size
    }
}
