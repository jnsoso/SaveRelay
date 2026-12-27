package app.saverelay.data

import android.content.Context
import android.net.Uri
import androidx.documentfile.provider.DocumentFile

/**
 * Files inside one emulator's folder, whichever way SaveRelay reaches them: a folder you picked
 * (Android's folder picker) or, for folders Android 13 hides (Android/data), through Shizuku.
 * Paths are relative to the folder and use "/".
 */
interface EmuFiles {
    data class Item(val dir: Boolean, val name: String, val modified: Long, val size: Long)
    /** Shown to the user, e.g. "Android/data/org.dolphinemu.dolphinemu/files". */
    val where: String
    fun list(path: String): List<Item>
    fun read(path: String): ByteArray
    fun write(path: String, data: ByteArray)
    fun remove(path: String)

    fun exists(path: String): Boolean {
        val parent = path.substringBeforeLast('/', "")
        val name = path.substringAfterLast('/')
        return list(parent).any { it.name.equals(name, ignoreCase = true) }
    }

    /** The real spelling of a child folder (Dolphin's "Card A" vs "card a"), or null. */
    fun dir(parent: String, name: String): String? =
        list(parent).firstOrNull { it.dir && it.name.equals(name, ignoreCase = true) }
            ?.let { if (parent.isEmpty()) it.name else "$parent/${it.name}" }

    /** Every file under path, as tar entries named relative to path (with prefix in front). */
    fun collect(path: String, prefix: String, out: MutableList<Tar.Entry>?, stamp: LongArray) {
        for (e in list(path).sortedBy { it.name }) {
            if (e.name.startsWith(".")) continue
            val full = if (path.isEmpty()) e.name else "$path/${e.name}"
            if (e.dir) collect(full, "$prefix${e.name}/", out, stamp)
            else {
                stamp[0] = maxOf(stamp[0], e.modified); stamp[1] += e.size; stamp[2]++
                out?.add(Tar.Entry(prefix + e.name, read(full)))
            }
        }
    }
}

/** A folder picked with Android's folder picker. */
class SafFiles(private val ctx: Context, private val tree: Uri) : EmuFiles {
    private val root get() = DocumentFile.fromTreeUri(ctx, tree)
    override val where: String get() = root?.name ?: "the folder you picked"

    private fun find(path: String): DocumentFile? {
        var d = root ?: return null
        if (path.isEmpty()) return d
        for (p in path.split('/')) d = d.listFiles().firstOrNull { it.name.equals(p, ignoreCase = true) } ?: return null
        return d
    }

    override fun list(path: String) = find(path)?.takeIf { it.isDirectory }?.listFiles()?.mapNotNull { f ->
        f.name?.let { EmuFiles.Item(f.isDirectory, it, f.lastModified(), f.length()) }
    } ?: emptyList()

    override fun read(path: String): ByteArray {
        val f = find(path) ?: throw IllegalStateException("$path is missing")
        return ctx.contentResolver.openInputStream(f.uri)?.use { it.readBytes() } ?: ByteArray(0)
    }

    override fun write(path: String, data: ByteArray) {
        val r = root ?: throw IllegalStateException("The folder isn't reachable. Pick it again in Settings.")
        val parts = path.split('/')
        var d = r
        for (p in parts.dropLast(1)) d = d.listFiles().firstOrNull { it.isDirectory && it.name.equals(p, ignoreCase = true) }
            ?: d.createDirectory(p) ?: throw IllegalStateException("Can't create folder $p")
        Saf.writeFile(ctx, d, parts.last(), data)
    }

    override fun remove(path: String) { find(path)?.delete() }
}

/**
 * A folder Android hides from apps, reached through Shizuku (see ShizukuFiles). Give it the
 * places the emulator may keep its folder; the first one that has something in it is used.
 */
class ShellFiles(private val ctx: Context, private val candidates: List<String>) : EmuFiles {
    @Volatile private var found: String? = null
    private fun base(): String? = found ?: ShizukuFiles.get(ctx)?.let { fs ->
        candidates.firstOrNull { runCatching { fs.list(it).isNotBlank() }.getOrDefault(false) }?.also { found = it }
    }
    override val where: String get() = (found ?: candidates.first()).removePrefix("/storage/emulated/0/")
    private fun fs() = ShizukuFiles.get(ctx)
        ?: throw IllegalStateException("SaveRelay can't reach the emulator's saves right now. Open Shizuku, tap Start, then try again.")
    private fun abs(path: String): String {
        val b = base() ?: throw IllegalStateException("Couldn't find the emulator's folder. Open the emulator once, then try again.")
        return if (path.isEmpty()) b else "$b/$path"
    }

    override fun list(path: String): List<EmuFiles.Item> {
        val fs = ShizukuFiles.get(ctx) ?: return emptyList()
        val b = base() ?: return emptyList()
        return fs.list(if (path.isEmpty()) b else "$b/$path").lines().mapNotNull { line ->
            val f = line.split('|', limit = 4)
            if (f.size < 4) null else EmuFiles.Item(f[0] == "d", f[3], f[1].toLongOrNull() ?: 0, f[2].toLongOrNull() ?: 0)
        }
    }
    override fun read(path: String): ByteArray = fs().read(abs(path))
    override fun write(path: String, data: ByteArray) {
        if (!fs().write(abs(path), data)) throw IllegalStateException("Couldn't write $path. Close the emulator and try again.")
    }
    override fun remove(path: String) { fs().remove(abs(path)) }
}

/** Writes a downloaded save, then checks every file reads back the same. */
internal fun EmuFiles.writeAndVerify(entries: List<Pair<String, ByteArray>>, app: String) {
    entries.forEach { (p, d) -> write(p, d) }
    val bad = entries.filter { (p, d) -> runCatching { !read(p).contentEquals(d) }.getOrDefault(true) }
    if (bad.isNotEmpty()) throw IllegalStateException("${bad.first().first} didn't save correctly. Close $app and try again.")
}

/** Backup before a download, same layout as the other connectors. */
internal fun backupTar(ctx: Context, backupRoot: DocumentFile?, platform: String, gameId: String, data: ByteArray) {
    val name = "${System.currentTimeMillis() / 1000}.tar"
    if (backupRoot != null) {
        Saf.writeFile(ctx, Saf.mkdirs(backupRoot, "SaveRelay backups", platform, gameId), name, data)
    } else {
        val folder = java.io.File(ctx.getExternalFilesDir(null), "backups/$platform/$gameId").apply { mkdirs() }
        java.io.File(folder, name).writeBytes(data)
    }
}
