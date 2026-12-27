package app.saverelay.data

import android.content.Context
import android.graphics.Bitmap
import androidx.documentfile.provider.DocumentFile

/**
 * Dolphin (GameCube and Wii). One connector per system, both reading the same Dolphin folder:
 * the "user" folder that has GC and Wii in it (or just the GC or Wii folder).
 *
 * GameCube: each game's .gci files from the memory card folders (GC/<region>/Card A, Dolphin's
 * default), grouped by the game's code like GALE01, plus whole memory card files
 * (MemoryCardA.USA.raw) if you use those instead. Wii: Wii/title/00010000/<game>/data.
 */
class DolphinConnector(
    private val ctx: Context,
    private val files: EmuFiles,
    override val platform: String,      // "gc" or "wii"
    override val id: String,
) : Connector {
    override val label = "Dolphin"
    override val launchPackage: String?
        get() = PACKAGES.firstOrNull { ctx.packageManager.getLaunchIntentForPackage(it) != null }
    override var lastWrite: String? = null
        private set

    // ------------------------------------------------------------ where things are

    private fun gcRoot(): String? = files.dir("", "GC")
        ?: "".takeIf { REGIONS.any { r -> files.dir("", r) != null } }

    private fun wiiTitles(): String? = files.dir("", "Wii")?.let { files.dir(it, "title") }
        ?: files.dir("", "title")
        ?: "".takeIf { files.dir("", "00010000") != null }

    private class Game(val id: String, val name: String, val folder: String, val files: List<EmuFiles.Item>, val icon: Bitmap?)

    private fun gcGames(): Map<String, Game> {
        val gc = gcRoot() ?: return emptyMap()
        val out = LinkedHashMap<String, Game>()
        for (region in REGIONS) {
            val rdir = files.dir(gc, region) ?: continue
            for (card in listOf("Card A", "Card B")) {
                val cdir = files.dir(rdir, card) ?: continue
                val gcis = files.list(cdir).filter { !it.dir && it.name.lowercase().endsWith(".gci") && it.size in 0x40..MAX_FILE }
                // group by the game code stored in each file (GALE01), not the file name
                val byCode = gcis.groupBy { f -> runCatching { gameCode(files.read("$cdir/${f.name}")) }.getOrNull() }
                for ((code, list) in byCode) {
                    if (code == null || out.containsKey(code)) continue
                    val first = runCatching { files.read("$cdir/${list.first().name}") }.getOrNull()
                    out[code] = Game(code, first?.let(::gciTitle) ?: "GameCube game $code", cdir, list.sortedBy { it.name },
                        first?.let(::gciIcon))
                }
            }
        }
        // whole memory cards (Dolphin's other memory card mode)
        files.list(gc).filter { !it.dir && Regex("(?i)MemoryCard[AB]\\.(USA|EUR|JAP)\\.raw").matches(it.name) }.forEach { f ->
            val slot = f.name[10].uppercaseChar(); val region = f.name.substring(12, 15).uppercase()
            val id = "MEMCARD-$slot-$region"
            out[id] = Game(id, "GameCube memory card $slot ($region)", gc, listOf(f), null)
        }
        return out
    }

    private fun wiiGames(): Map<String, Game> {
        val titles = wiiTitles() ?: return emptyMap()
        val out = LinkedHashMap<String, Game>()
        for (kind in WII_KINDS) {
            val kdir = files.dir(titles, kind) ?: continue
            for (t in files.list(kdir)) {
                if (!t.dir || !t.name.matches(Regex("[0-9a-fA-F]{8}"))) continue
                val code = hexToCode(t.name) ?: continue
                val folder = "$kdir/${t.name}"
                val data = files.dir(folder, "data") ?: continue
                val items = files.list(data)
                if (items.isEmpty()) continue
                val banner = items.firstOrNull { it.name.equals("banner.bin", true) }?.let { runCatching { files.read("$data/${it.name}") }.getOrNull() }
                out[code] = Game(code, banner?.let(::wiiTitle) ?: "Wii game $code", folder, items, banner?.let(::wiiIcon))
            }
        }
        return out
    }

    private fun games() = if (platform == "gc") gcGames() else wiiGames()

    /** The save as tar entries. GameCube: <region>/<card>/<file>; Wii: data/<files>. */
    private fun entries(g: Game, stamp: LongArray = LongArray(3), read: Boolean = true): List<Tar.Entry> {
        val out = ArrayList<Tar.Entry>()
        if (platform == "gc") {
            val prefix = if (g.id.startsWith("MEMCARD-")) "" else g.folder.split('/').takeLast(2).joinToString("/") + "/"
            for (f in g.files) {
                stamp[0] = maxOf(stamp[0], f.modified); stamp[1] += f.size; stamp[2]++
                if (read) out.add(Tar.Entry(prefix + f.name, files.read("${g.folder}/${f.name}")))
            }
        } else {
            files.collect("${g.folder}/data", "data/", if (read) out else null, stamp)
        }
        return out
    }

    override fun scan(): List<LocalSave> = games().values.map { g ->
        val stamp = LongArray(3)
        entries(g, stamp, read = false)
        val key = "$id:${files.where}/${g.folder}/${g.id}"
        val s = Saf.Stamp(stamp[0], stamp[1], stamp[2].toInt())
        val hash = Fingerprints.get(ctx, key, s) ?: SaveHash.of(entries(g), platform).also { Fingerprints.put(ctx, key, s, it) }
        LocalSave(platform, g.id, g.name, stamp[0] / 1000, hash, g.icon, label)
    }

    override fun pack(gameId: String): ByteArray {
        val g = games()[gameId] ?: throw IllegalStateException("No Dolphin save for this game yet")
        return Tar.write(entries(g))
    }

    override fun restore(gameId: String, tar: ByteArray): Int =
        if (platform == "gc") restoreGc(gameId, tar) else restoreWii(gameId, tar)

    private fun restoreGc(gameId: String, tar: ByteArray): Int {
        val gc = gcRoot() ?: files.dir("", "GC") ?: "GC"
        val all = Tar.read(tar).filter { e ->
            val n = e.path.substringAfterLast('/').lowercase()
            n.endsWith(".gci") || n.endsWith(".raw")
        }
        if (all.isEmpty()) throw IllegalStateException("This save has no GameCube memory card files in it")
        if (gameId.startsWith("MEMCARD-")) {
            val list = all.map { "$gc/${it.path.substringAfterLast('/')}".trimStart('/') to it.data }
            files.writeAndVerify(list, "Dolphin")
            lastWrite = "Dolphin ${gc.ifEmpty { "GC" }}"
            return list.size
        }
        val have = gcGames()[gameId]
        // where it goes: next to this device's copy, else the region in the tar (or from the game code), Card A
        val folder = have?.folder ?: run {
            val fromTar = all.first().path.split('/').let { if (it.size >= 3) it[it.size - 3] else null }
                ?.uppercase()?.takeIf { it in REGIONS }
            val region = fromTar ?: regionFor(gameId)
            listOf(gc, region, "Card A").filter { it.isNotEmpty() }.joinToString("/")
        }
        val list = all.map { "$folder/${it.path.substringAfterLast('/')}" to it.data }
        files.writeAndVerify(list, "Dolphin")
        // a download replaces the save: remove this game's other .gci files it doesn't have
        val keep = list.map { it.first.substringAfterLast('/').lowercase() }.toSet()
        have?.files?.filter { it.name.lowercase() !in keep }?.forEach { files.remove("$folder/${it.name}") }
        lastWrite = "Dolphin $folder"
        return list.size
    }

    private fun restoreWii(gameId: String, tar: ByteArray): Int {
        val all = Tar.read(tar).filter { e ->
            val p = e.path.split('/'); p.size >= 2 && p[0] == "data" && p.none { it.isEmpty() || it == "." || it == ".." }
        }
        if (all.isEmpty()) throw IllegalStateException("This save has no Wii save files in it")
        val have = wiiGames()[gameId]
        val folder = have?.folder ?: run {
            val titles = wiiTitles() ?: (files.dir("", "Wii")?.let { "$it/title" } ?: "Wii/title")
            val hex = codeToHex(gameId) ?: throw IllegalStateException("That doesn't look like a Wii game")
            listOf(titles, "00010000", hex).filter { it.isNotEmpty() }.joinToString("/")
        }
        val list = all.map { "$folder/${it.path}" to it.data }
        files.writeAndVerify(list, "Dolphin")
        if (have != null) {
            val old = ArrayList<Tar.Entry>()
            files.collect("$folder/data", "data/", old, LongArray(3))
            val keep = all.map { it.path }.toSet()
            old.filter { it.path !in keep }.forEach { files.remove("$folder/${it.path}") }
        }
        lastWrite = "Dolphin $folder"
        return list.size
    }

    override fun backup(gameId: String, backupRoot: DocumentFile?): Boolean {
        val g = games()[gameId] ?: return true
        backupTar(ctx, backupRoot, platform, gameId, Tar.write(entries(g)))
        return true
    }

    companion object {
        val PACKAGES = listOf("org.dolphinemu.dolphinemu", "org.dolphinemu.mmjr", "org.mm.jr", "org.dolphinemu.dolphinemu.debug")
        /** Where Dolphin keeps its folder on Android (Shizuku reaches the Android/data ones). */
        val SHIZUKU_FOLDERS = PACKAGES.map { "/storage/emulated/0/Android/data/$it/files" } + "/storage/emulated/0/dolphin-emu"
        private val REGIONS = listOf("USA", "EUR", "JAP")
        private val WII_KINDS = listOf("00010000", "00010004")
        private const val MAX_FILE = 8L * 1024 * 1024

        private fun regionFor(code: String) = when (code.getOrNull(3)) { 'P', 'D', 'F', 'S', 'I', 'X', 'Y' -> "EUR"; 'J' -> "JAP"; else -> "USA" }

        fun gameCode(gci: ByteArray): String? {
            if (gci.size < 0x40) return null
            val s = String(gci, 0, 6, Charsets.ISO_8859_1)
            return s.takeIf { it.all { c -> c.isLetterOrDigit() } }
        }

        private fun u16(b: ByteArray, o: Int) = ((b[o].toInt() and 0xff) shl 8) or (b[o + 1].toInt() and 0xff)
        private fun u32(b: ByteArray, o: Int) = (u16(b, o) shl 16) or u16(b, o + 2)

        private fun cleanText(s: String) = s.substringBefore('\u0000').trim().takeIf { t ->
            t.length >= 2 && t.count { it.code in 32..126 } >= t.length * 3 / 4
        }

        /** The game's name stored in the save (the first line of its memory card comment). */
        fun gciTitle(gci: ByteArray): String? {
            val at = 0x40 + u32(gci, 0x3C)
            if (at < 0x40 || at + 32 > gci.size) return null
            return cleanText(String(gci, at, 32, Charsets.ISO_8859_1))
        }

        /** The memory card icon, when it's stored in full colour (RGB5A3). */
        fun gciIcon(gci: ByteArray): Bitmap? = runCatching {
            val image = u32(gci, 0x2C); val bannerFmt = gci[0x07].toInt() and 3; val iconFmt = u16(gci, 0x30) and 3
            if (iconFmt != 2) return null
            val bannerSize = when (bannerFmt) { 1 -> 96 * 32 + 512; 2 -> 96 * 32 * 2; else -> 0 }
            rgb5a3(gci, 0x40 + image + bannerSize, 32, 32)
        }.getOrNull()

        /** Wii save banner: the game's name, UTF-16 at 0x20. */
        fun wiiTitle(banner: ByteArray): String? {
            if (banner.size < 0xA0 || String(banner, 0, 4, Charsets.ISO_8859_1) != "WIBN") return null
            return String(banner, 0x20, 0x40, Charsets.UTF_16BE).substringBefore('\u0000').trim().ifEmpty { null }
        }

        /** Wii save icon: 48x48 RGB5A3 after the 192x64 banner picture. */
        fun wiiIcon(banner: ByteArray): Bitmap? = runCatching {
            if (String(banner, 0, 4, Charsets.ISO_8859_1) != "WIBN") return null
            rgb5a3(banner, 0xA0 + 192 * 64 * 2, 48, 48)
        }.getOrNull()

        /** GameCube/Wii textures are stored in 4x4 tiles of 16-bit RGB5A3 pixels. */
        private fun rgb5a3(b: ByteArray, start: Int, w: Int, h: Int): Bitmap? {
            if (start < 0 || start + w * h * 2 > b.size) return null
            val px = IntArray(w * h)
            var o = start
            for (ty in 0 until h / 4) for (tx in 0 until w / 4) for (y in 0 until 4) for (x in 0 until 4) {
                val v = u16(b, o); o += 2
                val c = if (v and 0x8000 != 0) {
                    val r = (v shr 10) and 31; val g = (v shr 5) and 31; val bl = v and 31
                    (0xff shl 24) or ((r * 255 / 31) shl 16) or ((g * 255 / 31) shl 8) or (bl * 255 / 31)
                } else {
                    val a = (v shr 12) and 7; val r = (v shr 8) and 15; val g = (v shr 4) and 15; val bl = v and 15
                    ((a * 255 / 7) shl 24) or ((r * 17) shl 16) or ((g * 17) shl 8) or (bl * 17)
                }
                px[(ty * 4 + y) * w + tx * 4 + x] = c
            }
            return Bitmap.createBitmap(px, w, h, Bitmap.Config.ARGB_8888)
        }

        /** 524d4345 -> RMCE (the Wii's own folder name is the game code in hex). */
        fun hexToCode(hex: String): String? {
            val s = hex.chunked(2).map { it.toInt(16).toChar() }.joinToString("")
            return s.uppercase().takeIf { it.all { c -> c.isLetterOrDigit() } }
        }

        fun codeToHex(code: String): String? =
            code.takeIf { it.length == 4 && it.all { c -> c.isLetterOrDigit() } }?.map { "%02x".format(it.code) }?.joinToString("")
    }
}
