package app.saverelay.data

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import androidx.documentfile.provider.DocumentFile

/**
 * PPSSPP (PSP). Saves live in PSP/SAVEDATA, one folder per save (ULUS10041DATA00...).
 * A game is every save folder starting with the same game code (ULUS10041), so a game with
 * several save slots travels together. The name and icon come from the save's PARAM.SFO and
 * ICON0.PNG, the same files a real PSP (or a PS Vita running PSP games) uses.
 */
class PpssppConnector(private val ctx: Context, private val files: EmuFiles, override val id: String) : Connector {
    override val platform = "psp"
    override val label = "PPSSPP"
    override val launchPackage: String?
        get() = PACKAGES.firstOrNull { ctx.packageManager.getLaunchIntentForPackage(it) != null }
    override var lastWrite: String? = null
        private set

    /** The SAVEDATA folder, whether you picked PPSSPP's memory stick, its PSP folder or SAVEDATA itself. */
    private fun savedata(): String? = files.dir("", "PSP")?.let { files.dir(it, "SAVEDATA") }
        ?: files.dir("", "SAVEDATA")
        ?: "".takeIf { files.list("").any { it.dir && it.name.length >= 9 && CODE.matches(it.name.take(9)) } }

    private class Game(val id: String, val folders: List<String>)

    private fun games(): Map<String, Game> {
        val sd = savedata() ?: return emptyMap()
        return files.list(sd).filter { it.dir && !it.name.startsWith(".") }
            .groupBy { gameIdFor(it.name) }
            .mapValues { (id, list) -> Game(id, list.map { if (sd.isEmpty()) it.name else "$sd/${it.name}" }.sorted()) }
    }

    private fun entries(g: Game, out: MutableList<Tar.Entry>?, stamp: LongArray) {
        for (f in g.folders) files.collect(f, f.substringAfterLast('/') + "/", out, stamp)
    }

    private fun info(g: Game): Pair<String?, Bitmap?> {
        for (f in g.folders) {
            val items = files.list(f)
            val sfo = items.firstOrNull { it.name.equals("PARAM.SFO", true) }?.let { runCatching { files.read("$f/${it.name}") }.getOrNull() }
            val title = sfo?.let { sfoString(it, "TITLE") }
            val icon = items.firstOrNull { it.name.equals("ICON0.PNG", true) }?.let {
                runCatching { files.read("$f/${it.name}").let { b -> BitmapFactory.decodeByteArray(b, 0, b.size) } }.getOrNull()
            }
            if (title != null || icon != null) return title to icon
        }
        return null to null
    }

    override fun scan(): List<LocalSave> = games().values.mapNotNull { g ->
        val stamp = LongArray(3)
        entries(g, null, stamp)
        if (stamp[2] == 0L) return@mapNotNull null
        val key = "$id:${files.where}/${g.id}"
        val s = Saf.Stamp(stamp[0], stamp[1], stamp[2].toInt())
        val hash = Fingerprints.get(ctx, key, s) ?: run {
            val list = ArrayList<Tar.Entry>(); entries(g, list, LongArray(3))
            SaveHash.of(list, platform).also { Fingerprints.put(ctx, key, s, it) }
        }
        val (title, icon) = info(g)
        LocalSave(platform, g.id, title ?: "PSP game ${g.id}", stamp[0] / 1000, hash, icon, label)
    }

    override fun pack(gameId: String): ByteArray {
        val g = games()[gameId] ?: throw IllegalStateException("No PPSSPP save for this game yet")
        val list = ArrayList<Tar.Entry>(); entries(g, list, LongArray(3))
        return Tar.write(list)
    }

    override fun restore(gameId: String, tar: ByteArray): Int {
        val all = Tar.read(tar).filter { e ->
            val p = e.path.split('/'); p.size >= 2 && p.none { it.isEmpty() || it == "." || it == ".." }
        }
        if (all.isEmpty()) throw IllegalStateException("This save has no PSP save folders in it")
        val sd = savedata() ?: (files.dir("", "PSP")?.let { "$it/SAVEDATA" } ?: "PSP/SAVEDATA")
        val list = all.map { (if (sd.isEmpty()) it.path else "$sd/${it.path}") to it.data }
        files.writeAndVerify(list, "PPSSPP")
        // a download replaces the save: remove old files inside the save folders it wrote
        val keep = all.map { it.path }.toSet()
        for (folder in keep.map { it.substringBefore('/') }.toSet()) {
            val old = ArrayList<Tar.Entry>()
            val path = if (sd.isEmpty()) folder else "$sd/$folder"
            files.collect(path, "$folder/", old, LongArray(3))
            old.filter { it.path !in keep }.forEach { files.remove(if (sd.isEmpty()) it.path else "$sd/${it.path}") }
        }
        lastWrite = "PPSSPP ${sd.ifEmpty { "SAVEDATA" }}"
        return list.size
    }

    override fun backup(gameId: String, backupRoot: DocumentFile?): Boolean {
        if (games()[gameId] == null) return true
        backupTar(ctx, backupRoot, platform, gameId, pack(gameId))
        return true
    }

    companion object {
        val PACKAGES = listOf("org.ppsspp.ppsspp", "org.ppsspp.ppssppgold")
        val SHIZUKU_FOLDERS = listOf("/storage/emulated/0/PSP") +
            PACKAGES.map { "/storage/emulated/0/Android/data/$it/files/PSP" }
        private val CODE = Regex("[A-Z]{4}[0-9]{5}")

        fun gameIdFor(folder: String) = folder.take(9).takeIf { folder.length >= 9 && CODE.matches(it) }
            ?: folder.replace(Regex("[^A-Za-z0-9_.-]"), "_").take(64)

        /** A text value from a PARAM.SFO file. */
        fun sfoString(b: ByteArray, key: String): String? = runCatching {
            fun le32(o: Int) = (b[o].toInt() and 0xff) or ((b[o + 1].toInt() and 0xff) shl 8) or
                ((b[o + 2].toInt() and 0xff) shl 16) or ((b[o + 3].toInt() and 0xff) shl 24)
            fun le16(o: Int) = (b[o].toInt() and 0xff) or ((b[o + 1].toInt() and 0xff) shl 8)
            if (b.size < 20 || b[1] != 'P'.code.toByte() || b[2] != 'S'.code.toByte()) return null
            val keys = le32(8); val data = le32(12); val n = le32(16)
            for (i in 0 until n) {
                val e = 20 + i * 16
                val k = String(b, keys + le16(e), 32.coerceAtMost(b.size - keys - le16(e)), Charsets.UTF_8).substringBefore('\u0000')
                if (k == key) {
                    val len = le32(e + 4)
                    return String(b, data + le32(e + 12), len, Charsets.UTF_8).substringBefore('\u0000').trim().ifEmpty { null }
                }
            }
            null
        }.getOrNull()
    }
}
