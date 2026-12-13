package app.saverelay.data

import android.content.Context
import androidx.documentfile.provider.DocumentFile

/**
 * XenDroid+ (Xbox 360 on Android). It keeps each save unpacked:
 *   Android/data/xendroid.compose.fork/files/compose/content/<profile>/<title>/00000001/<save name>/<files>
 * Android 13 hides Android/data from other apps, so this goes through Shizuku (see ShizukuFiles).
 * The hub turns these files into a real 360 save and back (?layout=unpacked).
 */
class XenDroidConnector(private val ctx: Context) : Connector {
    override val id = "xendroid"
    override val platform = "x360"
    override val label = "XenDroid+"
    override val launchPackage = PACKAGE

    override var lastWrite: String? = null
        private set

    private data class Entry(val dir: Boolean, val modified: Long, val size: Long, val name: String)

    private fun fs() = ShizukuFiles.get(ctx)
        ?: throw IllegalStateException("SaveRelay can't reach XenDroid+'s saves right now. Open Shizuku, tap Start, then try again.")

    private fun ls(fs: app.saverelay.IFileService, path: String): List<Entry> =
        fs.list(path).lines().mapNotNull { line ->
            val f = line.split('|', limit = 4)
            if (f.size < 4) null else Entry(f[0] == "d", f[1].toLongOrNull() ?: 0, f[2].toLongOrNull() ?: 0, f[3])
        }

    private fun profiles(fs: app.saverelay.IFileService) =
        ls(fs, ROOT).filter { it.dir && it.name.matches(Regex("[0-9A-Fa-f]{16}")) }.map { "$ROOT/${it.name}" }

    /** Every file under dir as tar entries, paths relative to dir. Also the newest time and total size. */
    private fun collect(fs: app.saverelay.IFileService, dir: String, prefix: String, out: MutableList<Tar.Entry>?,
                        stamp: LongArray) {
        for (e in ls(fs, dir).sortedBy { it.name }) {
            if (e.dir) collect(fs, "$dir/${e.name}", "$prefix${e.name}/", out, stamp)
            else {
                stamp[0] = maxOf(stamp[0], e.modified); stamp[1] += e.size; stamp[2]++
                out?.add(Tar.Entry(prefix + e.name, fs.read("$dir/${e.name}")))
            }
        }
    }

    /** The game's folder of saves: <profile>/<title>/00000001, in whichever profile has it. */
    private fun savesDir(fs: app.saverelay.IFileService, title: String): String? =
        profiles(fs).firstNotNullOfOrNull { p ->
            ls(fs, p).firstOrNull { it.dir && it.name.equals(title, ignoreCase = true) }?.let { "$p/${it.name}/00000001" }
        }

    override fun scan(): List<LocalSave> {
        val fs = ShizukuFiles.get(ctx) ?: return emptyList()
        val out = ArrayList<LocalSave>()
        for (p in profiles(fs)) {
            for (t in ls(fs, p)) {
                if (!t.dir || !t.name.matches(Regex("[0-9A-Fa-f]{8}")) || t.name.uppercase() in SKIP) continue
                val dir = "$p/${t.name}/00000001"
                val stamp = LongArray(3)
                collect(fs, dir, "", null, stamp)
                if (stamp[2] == 0L) continue
                val key = "xendroid:$dir"
                val s = Saf.Stamp(stamp[0], stamp[1], stamp[2].toInt())
                val hash = Fingerprints.get(ctx, key, s) ?: run {
                    val entries = ArrayList<Tar.Entry>()
                    collect(fs, dir, "", entries, LongArray(3))
                    SaveHash.of(entries, platform).also { Fingerprints.put(ctx, key, s, it) }
                }
                val id = t.name.uppercase()
                out.add(LocalSave(platform, id, "Xbox 360 game $id", stamp[0] / 1000, hash, null, label))
            }
        }
        return out
    }

    override fun pack(gameId: String): ByteArray {
        val fs = fs()
        val dir = savesDir(fs, gameId) ?: throw IllegalStateException("No XenDroid+ save for this game yet")
        val entries = ArrayList<Tar.Entry>()
        collect(fs, dir, "", entries, LongArray(3))
        return Tar.write(entries)
    }

    override fun restore(gameId: String, tar: ByteArray): Int {
        val fs = fs()
        val entries = Tar.read(tar).filter { e ->
            val parts = e.path.split('/')
            parts.size >= 2 && parts.none { it.isEmpty() || it == "." || it == ".." }
        }
        if (entries.isEmpty()) throw IllegalStateException("This save has no files for XenDroid+")
        val dir = savesDir(fs, gameId) ?: profiles(fs).firstOrNull()?.let { "$it/${gameId.uppercase()}/00000001" }
            ?: throw IllegalStateException("Open XenDroid+ and start any game once, so it makes its profile folder. Then try again.")
        for (e in entries) {
            if (!fs.write("$dir/${e.path}", e.data))
                throw IllegalStateException("Couldn't write ${e.path}. Is XenDroid+ still open? Close it and try again.")
        }
        // A download replaces the save: remove old files the new save doesn't have, but only
        // inside the save folders we just wrote (the old save was backed up first).
        val written = entries.map { it.path }.toSet()
        for (save in written.map { it.substringBefore('/') }.toSet()) {
            val old = ArrayList<Tar.Entry>()
            collect(fs, "$dir/$save", "$save/", old, LongArray(3))
            old.filter { it.path !in written }.forEach { fs.remove("$dir/${it.path}") }
        }
        val bad = entries.filter { e -> runCatching { !fs.read("$dir/${e.path}").contentEquals(e.data) }.getOrDefault(true) }
        if (bad.isNotEmpty()) throw IllegalStateException(
            "${bad.size} file(s) didn't save correctly (${bad.first().path}). Close XenDroid+ and try again.")
        lastWrite = dir.removePrefix("/storage/emulated/0/")
        return entries.size
    }

    override fun backup(gameId: String, backupRoot: DocumentFile?): Boolean {
        val fs = ShizukuFiles.get(ctx) ?: return false
        val dir = savesDir(fs, gameId) ?: return true      // nothing to back up
        val entries = ArrayList<Tar.Entry>()
        collect(fs, dir, "", entries, LongArray(3))
        val data = Tar.write(entries)
        val name = "${System.currentTimeMillis() / 1000}.tar"
        if (backupRoot != null) {
            val folder = Saf.mkdirs(backupRoot, "SaveRelay backups", platform, gameId)
            Saf.writeFile(ctx, folder, name, data)
        } else {
            val folder = java.io.File(ctx.getExternalFilesDir(null), "backups/$platform/$gameId").apply { mkdirs() }
            java.io.File(folder, name).writeBytes(data)
        }
        return true
    }

    companion object {
        const val PACKAGE = "xendroid.compose.fork"
        const val ROOT = "/storage/emulated/0/Android/data/$PACKAGE/files/compose/content"
        private val SKIP = setOf("FFFE07D1", "00000000")   // the profile's own settings, not a game
    }
}
