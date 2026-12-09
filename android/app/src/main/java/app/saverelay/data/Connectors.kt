package app.saverelay.data

import android.content.Context
import android.graphics.Bitmap
import android.net.Uri
import androidx.documentfile.provider.DocumentFile

/** A save that exists on this device. */
data class LocalSave(
    val platform: String,
    val gameId: String,
    val name: String,
    val lastModified: Long,      // unix seconds
    val hash: String,
    val icon: Bitmap?,
    val location: String,        // human readable, e.g. "Cemu"
)

/**
 * A connector knows where one emulator keeps its saves.
 * Adding support for a new emulator = writing one more of these.
 */
interface Connector {
    val id: String            // stored in settings
    val platform: String      // hub platform id: "wiiu", "gc", "psp"...
    val label: String         // shown in the UI, e.g. "Cemu"
    val launchPackage: String? get() = null   // app to open with "Play now"
    fun scan(): List<LocalSave>
    fun pack(gameId: String): ByteArray
    /** Write a tar from the hub into the emulator's save folder. Returns files written. */
    fun restore(gameId: String, tar: ByteArray): Int
    /** Copy the current save somewhere safe before overwriting. */
    fun backup(gameId: String, backupRoot: DocumentFile?): Boolean
    /** Where the last restore() put the save, for showing to the user. */
    val lastWrite: String? get() = null
}

// ---------------------------------------------------------------- SAF helpers

internal object Saf {
    fun child(dir: DocumentFile, name: String): DocumentFile? = dir.listFiles().firstOrNull { it.name == name }

    fun path(root: DocumentFile, vararg parts: String): DocumentFile? {
        var d: DocumentFile = root
        for (p in parts) d = child(d, p) ?: return null
        return d
    }

    fun mkdirs(root: DocumentFile, vararg parts: String): DocumentFile {
        var d: DocumentFile = root
        for (p in parts) d = child(d, p) ?: d.createDirectory(p) ?: throw IllegalStateException("Can't create folder $p")
        return d
    }

    /** Recursively collect files as tar entries, paths relative to dir. */
    fun collect(ctx: Context, dir: DocumentFile, prefix: String, out: MutableList<Tar.Entry>) {
        for (f in dir.listFiles().sortedBy { it.name }) {
            val name = f.name ?: continue
            if (f.isDirectory) collect(ctx, f, "$prefix$name/", out)
            else ctx.contentResolver.openInputStream(f.uri)?.use { out.add(Tar.Entry(prefix + name, it.readBytes())) }
        }
    }

    /** Newest time, total size and file count of a folder: a cheap "did anything change?" check. */
    data class Stamp(val newest: Long, val bytes: Long, val files: Int)

    fun stamp(dir: DocumentFile): Stamp {
        var newest = 0L; var bytes = 0L; var files = 0
        fun walk(d: DocumentFile) {
            for (f in d.listFiles()) {
                if (f.isDirectory) walk(f)
                else { newest = maxOf(newest, f.lastModified()); bytes += f.length(); files++ }
            }
        }
        walk(dir)
        return Stamp(newest, bytes, files)
    }

    fun newest(dir: DocumentFile): Long {
        var best = 0L
        for (f in dir.listFiles()) {
            best = maxOf(best, if (f.isDirectory) newest(f) else f.lastModified())
        }
        return best
    }

    fun writeFile(ctx: Context, dir: DocumentFile, name: String, data: ByteArray) {
        val f = child(dir, name) ?: dir.createFile("application/octet-stream", name)
            ?: throw IllegalStateException("Can't create $name")
        ctx.contentResolver.openOutputStream(f.uri, "wt")?.use { it.write(data) }
            ?: throw IllegalStateException("Can't write $name")
    }

    /** Delete files under dir (paths relative to prefix) that aren't in keep. */
    fun deleteExcept(dir: DocumentFile, prefix: String, keep: Set<String>) {
        for (f in dir.listFiles()) {
            val name = f.name ?: continue
            if (f.isDirectory) deleteExcept(f, "$prefix$name/", keep)
            else if ("$prefix$name" !in keep) f.delete()
        }
    }

    /** Read back what was written and make sure it matches, byte for byte. Returns the paths that don't. */
    fun verify(ctx: Context, dir: DocumentFile, entries: List<Pair<String, ByteArray>>): List<String> =
        entries.filter { (rel, data) ->
            val parts = rel.split('/').filter { it.isNotEmpty() }
            val f = path(dir, *parts.toTypedArray())
            val back = f?.let { runCatching { ctx.contentResolver.openInputStream(it.uri)?.use { s -> s.readBytes() } }.getOrNull() }
            back == null || !back.contentEquals(data)
        }.map { it.first }

    /** Write entries under dir, creating folders as needed. */
    fun writeEntries(ctx: Context, dir: DocumentFile, entries: List<Pair<String, ByteArray>>): Int {
        var n = 0
        for ((path, data) in entries) {
            val parts = path.split('/').filter { it.isNotEmpty() && it != "." && it != ".." }
            if (parts.isEmpty()) continue
            val folder = if (parts.size > 1) mkdirs(dir, *parts.dropLast(1).toTypedArray()) else dir
            writeFile(ctx, folder, parts.last(), data)
            n++
        }
        return n
    }
}

// ---------------------------------------------------------------- Cemu (Wii U)

/**
 * Cemu on Android. In Cemu: Settings > General > Data storage > "Choose custom root",
 * then pick that same folder in SaveRelay. Saves live in mlc01/usr/save/00050000/<id>/.
 */
class CemuConnector(private val ctx: Context, private val rootUri: Uri) : Connector {
    override val id = "cemu"
    override val platform = "wiiu"
    override val label = "Cemu"
    override val launchPackage = "info.cemu.cemu"

    private val root: DocumentFile? get() = DocumentFile.fromTreeUri(ctx, rootUri)

    override var lastWrite: String? = null
        private set

    private fun savesDir(create: Boolean = false): DocumentFile? {
        val r = root ?: return null
        // Accept either the Cemu root or the mlc01 folder itself.
        val base = if (r.name == "mlc01") arrayOf("usr", "save", "00050000") else arrayOf("mlc01", "usr", "save", "00050000")
        return if (create) Saf.mkdirs(r, *base) else Saf.path(r, *base)
    }

    override fun scan(): List<LocalSave> {
        val dir = savesDir() ?: return emptyList()
        return dir.listFiles().filter { it.isDirectory && it.name?.matches(Regex("[0-9a-fA-F]{8}")) == true }
            .mapNotNull { gameDir ->
                val user = Saf.child(gameDir, "user") ?: return@mapNotNull null
                val lo = gameDir.name!!.lowercase()
                val meta = Saf.child(gameDir, "meta")
                val name = meta?.let { Saf.child(it, "meta.xml") }?.let { readName(it) } ?: "Wii U game 00050000$lo"
                val key = gameDir.uri.toString()
                val icon = Fingerprints.icons.getOrPut(key) { meta?.let { Saf.child(it, "iconTex.tga") }?.let { loadTga(it) } }
                // Reading every file is slow over Android's file access, so only do it when
                // something in the save folder changed since last time.
                val stamp = Saf.stamp(user)
                val hash = Fingerprints.get(ctx, key, stamp) ?: run {
                    val entries = ArrayList<Tar.Entry>()
                    Saf.collect(ctx, user, "user/", entries)
                    SaveHash.of(entries, platform).also { Fingerprints.put(ctx, key, stamp, it) }
                }
                LocalSave(platform, "00050000$lo", name, stamp.newest / 1000, hash, icon, label)
            }
    }

    override fun pack(gameId: String): ByteArray {
        val dir = savesDir()?.let { Saf.child(it, gameId.takeLast(8)) } ?: throw IllegalStateException("Save not found")
        val entries = ArrayList<Tar.Entry>()
        Saf.collect(ctx, dir, "", entries)
        return Tar.write(entries)
    }

    override fun restore(gameId: String, tar: ByteArray): Int {
        val entries = Tar.read(tar)
        val saves = savesDir(create = true) ?: throw IllegalStateException("Cemu folder not found")
        val gameDir = Saf.mkdirs(saves, gameId.takeLast(8).lowercase())
        val existingMeta = Saf.child(gameDir, "meta") != null

        // Account folder mapping, same rule as the Wii U app: one account in the save that
        // doesn't exist here -> put it in this emulator's account (Cemu uses 80000001).
        val accountRe = Regex("^user/(8[0-9a-fA-F]{7})/")
        val archiveAccounts = entries.mapNotNull { accountRe.find(it.path)?.groupValues?.get(1) }.toSet()
        val localAccounts = Saf.child(gameDir, "user")?.listFiles()
            ?.mapNotNull { it.name }?.filter { it.matches(Regex("8[0-9a-fA-F]{7}")) }?.toSet() ?: emptySet()
        var from: String? = null
        var to: String? = null
        if (archiveAccounts.size == 1) {
            val a = archiveAccounts.first()
            if (a !in localAccounts) {
                from = a
                to = localAccounts.minOrNull() ?: "80000001"
            }
        }
        val out = entries.mapNotNull { e ->
            when {
                e.path.startsWith("user/") -> {
                    val p = if (from != null && e.path.startsWith("user/$from/")) "user/$to/" + e.path.removePrefix("user/$from/") else e.path
                    p to e.data
                }
                e.path.startsWith("meta/") && !existingMeta -> e.path to e.data
                else -> null
            }
        }
        val n = Saf.writeEntries(ctx, gameDir, out)
        // A download replaces the save, so remove old files the new save doesn't have
        // (only inside the user folders we just wrote; the old save was backed up first).
        val written = out.map { it.first }.toSet()
        val touchedUserDirs = written.mapNotNull { Regex("^user/([^/]+)/").find(it)?.groupValues?.get(1) }.toSet()
        val user = Saf.child(gameDir, "user")
        for (name in touchedUserDirs) {
            val d = user?.let { Saf.child(it, name) } ?: continue
            Saf.deleteExcept(d, "user/$name/", written)
        }
        // Make sure the save really landed: read every file back and compare.
        val bad = Saf.verify(ctx, gameDir, out)
        if (bad.isNotEmpty()) throw IllegalStateException(
            "${bad.size} file(s) didn't save correctly (${bad.first()}). Is Cemu still open? Close it and try again.")
        val base = if (root?.name == "mlc01") "mlc01" else "${root?.name ?: "Cemu"}/mlc01"
        lastWrite = "$base/usr/save/00050000/${gameId.takeLast(8).lowercase()}/" +
            (touchedUserDirs.firstOrNull()?.let { "user/$it" } ?: "")
        return n
    }

    override fun backup(gameId: String, backupRoot: DocumentFile?): Boolean {
        val dir = savesDir()?.let { Saf.child(it, gameId.takeLast(8)) } ?: return true  // nothing to back up
        val target = backupRoot ?: root ?: return false
        val entries = ArrayList<Tar.Entry>()
        Saf.collect(ctx, dir, "", entries)
        val folder = Saf.mkdirs(target, "SaveRelay backups", platform, gameId)
        Saf.writeFile(ctx, folder, "${System.currentTimeMillis() / 1000}.tar", Tar.write(entries))
        return true
    }

    private fun readName(f: DocumentFile): String? {
        val xml = ctx.contentResolver.openInputStream(f.uri)?.use { String(it.readBytes()) } ?: return null
        for (tag in listOf("shortname_en", "longname_en")) {
            val m = Regex("<$tag[^>]*>([^<]+)</$tag>").find(xml) ?: continue
            return m.groupValues[1].replace("\n", " ").replace("&amp;", "&").replace("&apos;", "'").trim()
        }
        return null
    }

    /** iconTex.tga: 128x128 uncompressed 32-bit BGRA. */
    private fun loadTga(f: DocumentFile): Bitmap? = try {
        val b = ctx.contentResolver.openInputStream(f.uri)?.use { it.readBytes() } ?: return null
        val w = (b[12].toInt() and 0xFF) or ((b[13].toInt() and 0xFF) shl 8)
        val h = (b[14].toInt() and 0xFF) or ((b[15].toInt() and 0xFF) shl 8)
        if (b[2].toInt() != 2 || b[16].toInt() != 32 || w <= 0 || h <= 0) null
        else {
            val topDown = (b[17].toInt() and 0x20) != 0
            val off = 18 + (b[0].toInt() and 0xFF)
            val px = IntArray(w * h)
            for (y in 0 until h) for (x in 0 until w) {
                val sy = if (topDown) y else h - 1 - y
                val i = off + (sy * w + x) * 4
                px[y * w + x] = (0xFF shl 24) or ((b[i + 2].toInt() and 0xFF) shl 16) or
                    ((b[i + 1].toInt() and 0xFF) shl 8) or (b[i].toInt() and 0xFF)
            }
            Bitmap.createBitmap(px, w, h, Bitmap.Config.ARGB_8888)
        }
    } catch (e: Exception) {
        null
    }
}

// ---------------------------------------------------------------- simple save folders

/**
 * For emulators that keep one save file per game in a folder (RetroArch .srm, mGBA,
 * DuckStation memory cards, PPSSPP etc.). Each file = one game. The user picks the
 * folder and which system it is.
 */
private const val MAX_SAVE_FILE = 64L * 1024 * 1024

class FolderConnector(
    private val ctx: Context,
    private val rootUri: Uri,
    override val platform: String,
    override val label: String,
) : Connector {
    override val id = "folder:$platform"

    private val root: DocumentFile? get() = DocumentFile.fromTreeUri(ctx, rootUri)

    private fun gameIdFor(fileName: String) =
        fileName.substringBeforeLast('.').replace(Regex("[^A-Za-z0-9_.-]"), "_").take(64)

    override fun scan(): List<LocalSave> {
        val r = root ?: return emptyList()
        // Save files are small; skip anything big (a ROM or disc image in the same folder).
        return r.listFiles().filter { it.isFile && it.name != null && !it.name!!.startsWith(".") && it.length() <= MAX_SAVE_FILE }.map { f ->
            val data = ctx.contentResolver.openInputStream(f.uri)?.use { it.readBytes() } ?: ByteArray(0)
            val entries = listOf(Tar.Entry(f.name!!, data))
            LocalSave(platform, gameIdFor(f.name!!), f.name!!.substringBeforeLast('.'), f.lastModified() / 1000,
                SaveHash.of(entries, platform), null, label)
        }
    }

    private fun fileFor(gameId: String) = root?.listFiles()?.firstOrNull { it.isFile && gameIdFor(it.name ?: "") == gameId }

    override fun pack(gameId: String): ByteArray {
        val f = fileFor(gameId) ?: throw IllegalStateException("Save not found")
        val data = ctx.contentResolver.openInputStream(f.uri)?.use { it.readBytes() } ?: ByteArray(0)
        return Tar.write(listOf(Tar.Entry(f.name!!, data)))
    }

    override fun restore(gameId: String, tar: ByteArray): Int {
        val r = root ?: throw IllegalStateException("Folder not found")
        val entries = Tar.read(tar).filter { !it.path.contains('/') }
        entries.forEach { Saf.writeFile(ctx, r, it.path, it.data) }
        val bad = Saf.verify(ctx, r, entries.map { it.path to it.data })
        if (bad.isNotEmpty()) throw IllegalStateException("${bad.first()} didn't save correctly. Close the emulator and try again.")
        return entries.size
    }

    override fun backup(gameId: String, backupRoot: DocumentFile?): Boolean {
        val f = fileFor(gameId) ?: return true
        val target = backupRoot ?: root ?: return false
        val data = ctx.contentResolver.openInputStream(f.uri)?.use { it.readBytes() } ?: return false
        val folder = Saf.mkdirs(target, "SaveRelay backups", platform, gameId)
        Saf.writeFile(ctx, folder, "${System.currentTimeMillis() / 1000}.tar", Tar.write(listOf(Tar.Entry(f.name!!, data))))
        return true
    }
}

// ---------------------------------------------------------------- fingerprint cache

/**
 * Remembers each save folder's fingerprint together with a cheap stamp (newest time,
 * total size, file count). If the stamp hasn't changed, the files haven't either, so we
 * skip reading them. Kept in memory and in a small file so app restarts are fast too.
 */
internal object Fingerprints {
    private val mem = HashMap<String, Pair<Saf.Stamp, String>>()
    val icons = HashMap<String, android.graphics.Bitmap?>()
    private var loaded = false

    private fun file(ctx: Context) = java.io.File(ctx.cacheDir, "fingerprints.txt")

    @Synchronized
    fun get(ctx: Context, key: String, stamp: Saf.Stamp): String? {
        if (!loaded) {
            loaded = true
            runCatching {
                file(ctx).forEachLine { line ->
                    val p = line.split('\t')
                    if (p.size == 5) mem[p[4]] = Saf.Stamp(p[1].toLong(), p[2].toLong(), p[3].toInt()) to p[0]
                }
            }
        }
        return mem[key]?.takeIf { it.first == stamp }?.second
    }

    @Synchronized
    fun put(ctx: Context, key: String, stamp: Saf.Stamp, hash: String) {
        mem[key] = stamp to hash
        runCatching {
            file(ctx).writeText(mem.entries.joinToString("") { (k, v) ->
                "${v.second}\t${v.first.newest}\t${v.first.bytes}\t${v.first.files}\t$k\n"
            })
        }
    }
}
