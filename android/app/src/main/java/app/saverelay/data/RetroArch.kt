package app.saverelay.data

import android.content.Context
import android.net.Uri
import androidx.documentfile.provider.DocumentFile

/**
 * RetroArch, any core. Pick RetroArch's saves folder once (usually RetroArch/saves).
 *
 * Works whether or not RetroArch sorts saves into a folder per core ("Sort Saves into Folders
 * by Core Name"). A game is every save file sharing a name, like "Pokemon Emerald.srm" with its
 * ".rtc" clock file. The game id is that name, so the same game matches across devices however
 * each one sorts its folders. Save states (.state, .state1...) are left alone.
 */
class RetroArchConnector(private val ctx: Context, private val rootUri: Uri) : Connector {
    override val id = "folder:retroarch"
    override val platform = "retroarch"
    override val label = "RetroArch"
    override val launchPackage: String?
        get() = PACKAGES.firstOrNull { ctx.packageManager.getLaunchIntentForPackage(it) != null }

    override var lastWrite: String? = null
        private set

    private val root: DocumentFile? get() = DocumentFile.fromTreeUri(ctx, rootUri)

    private class Found(val folder: DocumentFile, val core: String?, val files: List<DocumentFile>)

    private fun gameIdFor(base: String) = base.replace(Regex("[^A-Za-z0-9_.-]"), "_").take(64)

    private fun read(f: DocumentFile): ByteArray =
        ctx.contentResolver.openInputStream(f.uri)?.use { it.readBytes() } ?: ByteArray(0)

    private fun isSave(f: DocumentFile): Boolean {
        val n = f.name ?: return false
        if (!f.isFile || n.startsWith(".")) return false
        return n.substringAfterLast('.', "").lowercase() in EXTENSIONS && f.length() <= MAX_FILE
    }

    private fun isCoreFolder(d: DocumentFile) =
        d.isDirectory && d.name != null && !d.name!!.startsWith(".") && d.name != BACKUP_DIR

    /** Every game, from the top folder and the per-core folders. */
    private fun games(): Map<String, Found> {
        val r = root ?: return emptyMap()
        val out = LinkedHashMap<String, Found>()
        fun add(folder: DocumentFile, core: String?) {
            folder.listFiles().filter(::isSave).groupBy { it.name!!.substringBeforeLast('.') }.forEach { (base, files) ->
                val id = gameIdFor(base)
                val prev = out[id]
                // the same game in two places (sorting was switched on later): keep the newer one
                if (prev == null || files.maxOf { it.lastModified() } > prev.files.maxOf { it.lastModified() })
                    out[id] = Found(folder, core, files.sortedBy { it.name })
            }
        }
        add(r, null)
        r.listFiles().filter(::isCoreFolder).forEach { add(it, it.name) }
        return out
    }

    /** Which system a save is from, for showing next to its name. */
    private fun system(core: String?, files: List<DocumentFile>): String? {
        val c = core?.lowercase() ?: ""
        if (c.isNotEmpty()) CORE_SYSTEMS.firstOrNull { c.contains(it.first) }?.let { return it.second }
        val exts = files.map { it.name!!.substringAfterLast('.').lowercase() }
        return when {
            exts.any { it == "mcr" || it == "mcd" } -> "PS1"
            exts.any { it in N64_EXTENSIONS } -> "N64"
            exts.any { it == "dsv" } -> "DS"
            else -> null
        }
    }

    override fun scan(): List<LocalSave> = games().map { (id, g) ->
        val entries = g.files.map { f -> Tar.Entry(f.name!!, read(f)) }
        val base = g.files.first().name!!.substringBeforeLast('.')
        val sys = system(g.core, g.files)
        LocalSave(platform, id, if (sys != null) "$base ($sys)" else base, g.files.maxOf { it.lastModified() } / 1000,
            SaveHash.of(entries, platform), null, label)
    }

    /** A per-core folder name goes into the tar, so another device sorting by core puts it in the same place. */
    override fun pack(gameId: String): ByteArray {
        val g = games()[gameId] ?: throw IllegalStateException("Save not found")
        return Tar.write(g.files.map { f -> Tar.Entry(g.core?.let { "$it/${f.name}" } ?: f.name!!, read(f)) })
    }

    private fun sortsByCore(r: DocumentFile) =
        r.listFiles().any { d -> isCoreFolder(d) && d.listFiles().any(::isSave) }

    override fun restore(gameId: String, tar: ByteArray): Int {
        val r = root ?: throw IllegalStateException("RetroArch's saves folder isn't reachable. Pick it again in Settings.")
        val all = Tar.read(tar).filter { e ->
            e.path.substringAfterLast('/').substringAfterLast('.', "").lowercase() in EXTENSIONS
        }
        if (all.isEmpty()) throw IllegalStateException("This save has no RetroArch save files in it")
        val core = all.first().path.substringBeforeLast('/', "").substringAfterLast('/').ifEmpty { null }
        // Where it goes: next to this device's own copy of the game, else the matching core folder,
        // else a new core folder if this RetroArch sorts by core, else the top folder.
        val folder = games()[gameId]?.folder
            ?: core?.let { c -> r.listFiles().firstOrNull { isCoreFolder(it) && it.name.equals(c, ignoreCase = true) } }
            ?: if (core != null && sortsByCore(r)) Saf.mkdirs(r, core) else r
        val entries = all.map { it.path.substringAfterLast('/') to it.data }
        entries.forEach { (name, data) -> Saf.writeFile(ctx, folder, name, data) }
        val bad = Saf.verify(ctx, folder, entries)
        if (bad.isNotEmpty()) throw IllegalStateException("${bad.first()} didn't save correctly. Close RetroArch and try again.")
        lastWrite = if (folder.uri == r.uri) "RetroArch saves" else "RetroArch saves/${folder.name}"
        return entries.size
    }

    override fun backup(gameId: String, backupRoot: DocumentFile?): Boolean {
        if (games()[gameId] == null) return true
        val target = backupRoot ?: root ?: return false
        val folder = Saf.mkdirs(target, BACKUP_DIR, platform, gameId)
        Saf.writeFile(ctx, folder, "${System.currentTimeMillis() / 1000}.tar", pack(gameId))
        return true
    }

    companion object {
        /** The Play Store, 64-bit and 32-bit builds. */
        val PACKAGES = listOf("com.retroarch", "com.retroarch.aarch64", "com.retroarch.ra32")
        private const val BACKUP_DIR = "SaveRelay backups"
        private const val MAX_FILE = 16L * 1024 * 1024
        private val N64_EXTENSIONS = setOf("mpk", "eep", "fla", "sra")
        /** In-game save files. Save states are deliberately not here. */
        private val EXTENSIONS = setOf("srm", "sav", "rtc", "mcr", "mcd", "dsv", "bkr", "brm") + N64_EXTENSIONS
        private val CORE_SYSTEMS = listOf(
            "mgba" to "GBA", "gpsp" to "GBA", "vba" to "GBA", "gambatte" to "Game Boy", "sameboy" to "Game Boy",
            "gearboy" to "Game Boy", "snes9x" to "SNES", "bsnes" to "SNES", "mesen-s" to "SNES",
            "mesen" to "NES", "nestopia" to "NES", "fceumm" to "NES", "quicknes" to "NES",
            "mupen64" to "N64", "parallel" to "N64", "beetle psx" to "PS1", "mednafen psx" to "PS1",
            "swanstation" to "PS1", "pcsx" to "PS1", "duckstation" to "PS1", "genesis plus" to "Mega Drive",
            "picodrive" to "Mega Drive", "desmume" to "DS", "melonds" to "DS", "ppsspp" to "PSP",
            "flycast" to "Dreamcast", "beetle saturn" to "Saturn", "yabause" to "Saturn", "stella" to "Atari 2600",
        )
    }
}
