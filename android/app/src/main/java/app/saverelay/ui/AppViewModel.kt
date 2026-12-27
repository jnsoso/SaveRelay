package app.saverelay.ui

import android.app.Application
import android.content.Intent
import android.graphics.Bitmap
import android.net.Uri
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.graphics.asImageBitmap
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import app.saverelay.data.CemuConnector
import app.saverelay.data.Destination
import app.saverelay.data.Connector
import app.saverelay.data.FolderConnector
import app.saverelay.data.RetroArchConnector
import app.saverelay.data.ShizukuFiles
import app.saverelay.data.XenDroidConnector
import app.saverelay.data.FolderSetup
import app.saverelay.data.GitHubUpdates
import app.saverelay.data.HubClient
import app.saverelay.data.HubException
import app.saverelay.data.HubSave
import app.saverelay.data.HubVersion
import app.saverelay.data.LocalSave
import app.saverelay.data.Settings
import app.saverelay.data.WhatsNew
import app.saverelay.data.Themes
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

enum class HubState { CHECKING, ONLINE, OFFLINE, NOT_SET }
enum class SyncState { LOCAL_ONLY, HUB_ONLY, IN_SYNC, HUB_NEWER, LOCAL_NEWER, SENT_TO_YOU, CONFLICT }

data class GameRow(
    val platform: String,
    val gameId: String,
    val name: String,
    val local: LocalSave?,
    val hub: HubSave?,
    val connector: Connector?,
    val hubIcon: Bitmap? = null,
    val playSeconds: Long = 0,
) {
    val key get() = "$platform/$gameId"
    /** The id the hub knows this game by. Usually the same; different when the save on the
     *  hub came from another region's copy of the game (matched by name). */
    val hubId get() = hub?.gameId ?: gameId
    val otherRegion get() = hub != null && !hub.gameId.equals(gameId, true)
    val icon: Bitmap? get() = local?.icon ?: hubIcon
    val state: SyncState
        get() = when {
            hub != null && local == null && hub.forMe -> SyncState.SENT_TO_YOU
            local == null -> SyncState.HUB_ONLY
            hub == null -> SyncState.LOCAL_ONLY
            hub.hash.isNotEmpty() && hub.hash == local.hash -> SyncState.IN_SYNC
            // both changed since this device last synced
            hub.baseHash.isNotEmpty() && local.hash != hub.baseHash && hub.hash != hub.baseHash -> SyncState.CONFLICT
            hub.forMe -> SyncState.SENT_TO_YOU
            hub.time > local.lastModified + 60 -> SyncState.HUB_NEWER
            else -> SyncState.LOCAL_NEWER
        }
}

data class Confirm(val title: String, val body: String, val ok: String, val action: () -> Unit)
data class Message(val ok: Boolean, val title: String, val body: String, val actionLabel: String? = null, val action: (() -> Unit)? = null)
data class SendTo(val row: GameRow, val options: List<Destination>, val selected: Int, val label: String = "")

class AppViewModel(app: Application) : AndroidViewModel(app) {
    val settings = Settings(app)

    var hubState by mutableStateOf(HubState.CHECKING); private set
    /** Why the hub didn't answer, shown next to "Hub offline" when it's not just unreachable. */
    var hubError by mutableStateOf<String?>(null); private set
    var hubAddress by mutableStateOf(settings.hub); private set
    var rows by mutableStateOf<List<GameRow>>(emptyList()); private set
    var loading by mutableStateOf(false); private set
    var selectedKey by mutableStateOf<String?>(null)
    var filter by mutableStateOf("all")
    var busy by mutableStateOf<String?>(null); private set
    var confirm by mutableStateOf<Confirm?>(null)
    var message by mutableStateOf<Message?>(null)
    var toast by mutableStateOf<String?>(null)
    var versions by mutableStateOf<List<HubVersion>>(emptyList()); private set
    var showSettings by mutableStateOf(false)
    var updateVersion by mutableStateOf<String?>(null); private set
    // Set when the update was found on GitHub directly (hub not reachable): where to get it.
    private var updateApkUrl: String? = null
    var nowPlaying by mutableStateOf<List<Triple<String, String, Long>>>(emptyList()); private set
    var sendTo by mutableStateOf<SendTo?>(null)
    var dualScreen by mutableStateOf(false)
    var onDualSettingChanged: (() -> Unit)? = null
    private val iconCache = HashMap<String, Bitmap?>()
    private var playSession: Pair<String, Long>? = null   // game key + when you started playing

    val selected: GameRow? get() = rows.firstOrNull { it.key == selectedKey } ?: visibleRows().firstOrNull()

    /** One console's games in the list. A folded console keeps its heading but shows no games. */
    data class Group(val platform: String, val count: Int, val rows: List<GameRow>)

    var folded by mutableStateOf(settings.folded); private set

    fun toggleFold(platform: String) {
        folded = if (platform in folded) folded - platform else folded + platform
        settings.folded = folded
    }

    /** With All picked and games from 2+ consoles: the list grouped by console, the most recent
     *  console first (rows are newest first). Otherwise null, for a plain list. */
    fun groups(): List<Group>? {
        if (filter != "all") return null
        val platforms = rows.map { it.platform }.distinct()
        if (platforms.size < 2) return null
        return platforms.map { p ->
            val list = rows.filter { it.platform == p }
            Group(p, list.size, if (p in folded) emptyList() else list)
        }
    }

    /** The games you can move between with the D-pad, in the order they're shown. */
    fun visibleRows(): List<GameRow> = groups()?.flatMap { it.rows }
        ?: if (filter == "all") rows else rows.filter { it.platform == filter }

    fun connectors(): List<Connector> {
        val ctx = getApplication<Application>()
        val list = ArrayList<Connector>()
        settings.cemuRoot?.let { list.add(CemuConnector(ctx, it)) }
        settings.folders.forEach {
            val uri = Uri.parse(it.uri)
            list.add(when (it.platform) {
                "retroarch" -> RetroArchConnector(ctx, uri)
                "gc", "wii" -> app.saverelay.data.DolphinConnector(ctx, app.saverelay.data.SafFiles(ctx, uri), it.platform, "folder:${it.platform}")
                "psp" -> app.saverelay.data.PpssppConnector(ctx, app.saverelay.data.SafFiles(ctx, uri), "folder:psp")
                else -> FolderConnector(ctx, uri, it.platform, it.label)
            })
        }
        if (settings.xendroid) list.add(XenDroidConnector(ctx))
        if (settings.dolphinShizuku) {
            val files = dolphinFiles ?: app.saverelay.data.ShellFiles(ctx, app.saverelay.data.DolphinConnector.SHIZUKU_FOLDERS).also { dolphinFiles = it }
            list.add(app.saverelay.data.DolphinConnector(ctx, files, "gc", "dolphin:gc"))
            list.add(app.saverelay.data.DolphinConnector(ctx, files, "wii", "dolphin:wii"))
        }
        if (settings.ppssppShizuku) {
            val files = ppssppFiles ?: app.saverelay.data.ShellFiles(ctx, app.saverelay.data.PpssppConnector.SHIZUKU_FOLDERS).also { ppssppFiles = it }
            list.add(app.saverelay.data.PpssppConnector(ctx, files, "ppsspp:psp"))
        }
        return list
    }

    private var dolphinFiles: app.saverelay.data.ShellFiles? = null
    private var ppssppFiles: app.saverelay.data.ShellFiles? = null

    val hasConnectors get() = settings.cemuRoot != null || settings.folders.isNotEmpty() || settings.xendroid ||
        settings.dolphinShizuku || settings.ppssppShizuku

    // ------------------------------------------------------------ XenDroid+ (through Shizuku)

    var shizukuState by mutableStateOf(ShizukuFiles.State.NOT_INSTALLED); private set

    fun checkShizuku() {
        shizukuState = ShizukuFiles.state(getApplication<Application>())
    }

    fun setXenDroid(on: Boolean) {
        settings.xendroid = on
        checkShizuku()
        if (on && shizukuState == ShizukuFiles.State.NEEDS_PERMISSION) ShizukuFiles.requestPermission()
        refresh()
    }

    fun allowShizuku() = ShizukuFiles.requestPermission()

    fun setDolphin(on: Boolean) {
        settings.dolphinShizuku = on; dolphinFiles = null
        checkShizuku()
        if (on && shizukuState == ShizukuFiles.State.NEEDS_PERMISSION) ShizukuFiles.requestPermission()
        refresh()
    }

    fun setPpsspp(on: Boolean) {
        settings.ppssppShizuku = on; ppssppFiles = null
        checkShizuku()
        if (on && shizukuState == ShizukuFiles.State.NEEDS_PERMISSION) ShizukuFiles.requestPermission()
        refresh()
    }

    fun openApp(pkg: String) {
        getApplication<Application>().packageManager.getLaunchIntentForPackage(pkg)?.let { launch(it) }
    }

    /** Set by the activity: opens things on the top screen, even when tapped on the bottom one. */
    var launcher: ((Intent) -> Boolean)? = null

    /** Open another app, a web page or a settings screen. Always lands on the top (main) screen:
     *  started from the Thor's bottom screen it would otherwise open down there, squashed. */
    fun launch(intent: Intent): Boolean {
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        launcher?.let { if (it(intent)) return true }
        return runCatching { getApplication<Application>().startActivity(intent) }.isSuccess
    }

    fun openUrl(url: String) {
        launch(Intent(Intent.ACTION_VIEW, Uri.parse(url)))
    }

    init {
        ShizukuFiles.onPermissionResult { ok -> checkShizuku(); if (ok) refresh() }
        checkShizuku()
        refresh(discoverIfMissing = true)
    }

    fun refresh(discoverIfMissing: Boolean = false) {
        // Don't rescan saves while a transfer is reading or writing them.
        if (loading || busy != null) return
        loading = true
        viewModelScope.launch {
            if (settings.hub.isEmpty() && discoverIfMissing) {
                hubState = HubState.CHECKING
                withContext(Dispatchers.IO) { HubClient.discover() }?.let { setHub(it, refreshAfter = false) }
            }
            if (settings.xendroid || settings.dolphinShizuku || settings.ppssppShizuku) checkShizuku()
            val conns = connectors()
            val platforms = (conns.map { it.platform } + listOf("wiiu")).distinct()
            // Talk to the hub first, so a slow save scan can't make it look offline.
            var hubSaves: List<HubSave> = emptyList()
            if (settings.hub.isEmpty()) {
                hubState = HubState.NOT_SET
            } else {
                hubState = HubState.CHECKING
                hubSaves = withContext(Dispatchers.IO) {
                    fun talk(address: String): List<HubSave> {
                        val c = HubClient(address)
                        c.hello(settings.device, conns.map { it.platform }.distinct(), settings.deviceLabel)
                        return platforms.flatMap { c.list(it, settings.device) }
                    }
                    try {
                        talk(settings.hub).also { hubState = HubState.ONLINE; hubError = null }
                    } catch (e: HubException) {
                        hubError = e.message
                        // The hub may have a new address (new router lease, VPN...). Look for it once.
                        val found = HubClient.discover()
                        if (found != null && found != settings.hub) {
                            runCatching { talk(found) }.getOrNull()?.also {
                                withContext(Dispatchers.Main) { setHub(found, refreshAfter = false) }
                                hubState = HubState.ONLINE
                            } ?: emptyList<HubSave>().also { hubState = HubState.OFFLINE }
                        } else {
                            hubState = HubState.OFFLINE
                            emptyList()
                        }
                    }
                }
            }
            // You're looking at the app now, so don't also notify about these saves.
            if (hubState == HubState.ONLINE) runCatching { app.saverelay.data.NewSaveChecker.markSeen(getApplication<Application>(), hubSaves) }
            // "Seasons & holidays" follows the calendar: pick up today's look from the hub.
            if (hubState == HubState.ONLINE) refreshSeasonTheme()
            val locals = withContext(Dispatchers.IO) {
                conns.flatMap { c -> runCatching { c.scan().map { it to c } }.getOrDefault(emptyList()) }
            }
            val byKey = LinkedHashMap<String, GameRow>()
            fun simple(n: String) = n.lowercase().replace(Regex("[^a-z0-9]"), "")
            val localIds = locals.map { "${it.first.platform}/${it.first.gameId.lowercase()}" }.toSet()
            // Names for emulator saves that carry none (XenDroid+), from the games the Xbox 360 told the hub about.
            val knownNames = if (hubState == HubState.ONLINE && locals.any { it.first.platform == "x360" })
                withContext(Dispatchers.IO) { runCatching { HubClient(settings.hub).names("x360") }.getOrDefault(emptyMap()) }
            else emptyMap()
            for ((l, c) in locals) {
                val h = hubSaves.firstOrNull { it.platform == l.platform && it.gameId.equals(l.gameId, true) }
                    // Same game from another region (e.g. a US Wii U and a European copy in Cemu):
                    // match by name, but only if this device doesn't have that exact id too.
                    ?: hubSaves.firstOrNull {
                        it.platform == l.platform && l.platform == "wiiu" && simple(it.name).length >= 4 &&
                            simple(it.name) == simple(l.name) && "${it.platform}/${it.gameId.lowercase()}" !in localIds
                    }
                // XenDroid+ saves don't carry the game's name; the hub's copy (from the 360) does.
                val name = if (l.platform == "x360") h?.name?.takeIf { !it.equals(l.gameId, true) }
                    ?: knownNames[l.gameId.uppercase()] ?: l.name else l.name
                byKey["${l.platform}/${l.gameId.lowercase()}"] = GameRow(l.platform, l.gameId, name, l, h, c)
            }
            // Saves on the hub that this device can take (it has a connector for that system).
            val matched = byKey.values.mapNotNull { it.hub }.map { "${it.platform}/${it.gameId.lowercase()}" }.toSet()
            for (h in hubSaves) {
                val k = "${h.platform}/${h.gameId.lowercase()}"
                if (k in byKey || k in matched) continue
                val c = conns.firstOrNull { it.platform == h.platform } ?: continue
                byKey[k] = GameRow(h.platform, h.gameId, h.name, null, h, c)
            }
            // real icons from the hub for games that don't have one here, plus play time
            val play = if (hubState == HubState.ONLINE) withContext(Dispatchers.IO) {
                runCatching { HubClient(settings.hub).playtime() }.getOrDefault(emptyMap())
            } else emptyMap()
            if (hubState == HubState.ONLINE && (updateVersion == null || updateApkUrl != null)) {
                val v = withContext(Dispatchers.IO) {
                    runCatching { HubClient(settings.hub).checkUpdate("android", appVersion()) }.getOrNull()
                }
                if (v != null) { updateVersion = v; updateApkUrl = null }
            } else if (hubState != HubState.ONLINE && updateVersion == null) {
                // No hub right now (away from home, PC off): ask GitHub directly instead.
                withContext(Dispatchers.IO) { runCatching { GitHubUpdates.check(appVersion()) }.getOrNull() }?.let {
                    updateVersion = it.version
                    updateApkUrl = it.apkUrl
                }
            }
            nowPlaying = if (hubState == HubState.ONLINE) withContext(Dispatchers.IO) {
                runCatching { HubClient(settings.hub).nowPlaying() }.getOrDefault(emptyList())
            } else emptyList()
            val needIcons = byKey.values.filter { it.local?.icon == null && it.hub != null && it.key.lowercase() !in iconCache }
            if (needIcons.isNotEmpty()) withContext(Dispatchers.IO) {
                val c = HubClient(settings.hub)
                for (r in needIcons) {
                    val bytes = c.icon(r.platform, r.hubId)
                    iconCache[r.key.lowercase()] = bytes?.let { android.graphics.BitmapFactory.decodeByteArray(it, 0, it.size) }
                }
            }
            for ((k, r) in byKey.toList()) {
                byKey[k] = r.copy(hubIcon = iconCache[r.key.lowercase()], playSeconds = play[k] ?: 0L)
            }
            rows = byKey.values.sortedWith(compareBy<GameRow>(
                { it.state != SyncState.SENT_TO_YOU }, { it.state != SyncState.HUB_NEWER }, { it.name.lowercase() }))
            loading = false
            loadVersions()
            if (playSession != null) finishPlaySession()
            else if (!(settings.autoInstall && autoInstall())) autoUpload()
        }
    }

    fun select(row: GameRow) {
        selectedKey = row.key
        loadVersions()
    }

    private fun loadVersions() {
        val row = selected
        versions = emptyList()
        if (row?.hub == null || hubState != HubState.ONLINE) return
        viewModelScope.launch {
            versions = withContext(Dispatchers.IO) {
                runCatching { HubClient(settings.hub).versions(row.platform, row.hubId) }.getOrDefault(emptyList())
            }
        }
    }

    fun setHub(address: String, refreshAfter: Boolean = true) {
        var a = address.trim().removePrefix("http://").trimEnd('/')
        if (a.isNotEmpty() && !a.contains(':')) a += ":8642"
        settings.hub = a
        hubAddress = a
        if (refreshAfter) refresh()
    }

    fun discover(onResult: (String?) -> Unit) {
        viewModelScope.launch {
            val found = withContext(Dispatchers.IO) { HubClient.discover(2000) }
            onResult(found)
        }
    }

    fun setCemuRoot(uri: Uri) {
        takePermission(uri)
        settings.cemuRoot = uri
        refresh()
    }

    fun removeCemu() {
        settings.cemuRoot = null
        refresh()
    }

    fun addFolder(uri: Uri, platform: String, label: String) {
        takePermission(uri)
        settings.folders = settings.folders.filter { it.platform != platform } + FolderSetup(uri.toString(), platform, label)
        refresh()
    }

    fun removeFolder(platform: String) {
        settings.folders = settings.folders.filter { it.platform != platform }
        refresh()
    }

    private fun takePermission(uri: Uri) {
        runCatching {
            getApplication<Application>().contentResolver.takePersistableUriPermission(
                uri, Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION)
        }
    }

    // ------------------------------------------------------------ actions

    /** Upload: first ask where it should go (keep on hub / another device / Cemu on the PC). */
    fun askUpload(row: GameRow) {
        viewModelScope.launch {
            busy = "Checking where it can go..."
            val dests = withContext(Dispatchers.IO) {
                runCatching { HubClient(settings.hub).destinations(row.platform, settings.device) }.getOrDefault(emptyList())
            }
            busy = null
            val options = listOf(Destination("", "Keep on the hub", "hub")) + dests
            sendTo = SendTo(row, options, if (options.size > 1) 1 else 0)
        }
    }

    fun confirmSendTo() {
        val s = sendTo ?: return
        sendTo = null
        upload(s.row, s.options[s.selected], s.label.trim())
    }

    val unsyncedCount get() = rows.count { it.state == SyncState.LOCAL_ONLY || it.state == SyncState.LOCAL_NEWER }

    /** Upload every save that isn't on the hub yet or changed since. Nothing local changes. */
    fun askBackupAll() {
        val todo = rows.filter { it.state == SyncState.LOCAL_ONLY || it.state == SyncState.LOCAL_NEWER }
        if (todo.isEmpty()) { toast = "Everything is already backed up"; return }
        confirm = Confirm("Back up all?",
            "Upload the ${todo.size} save${if (todo.size == 1) "" else "s"} that aren't on the hub yet or changed since the last upload.",
            "Back up") {
            viewModelScope.launch {
                var ok = 0
                for (r in todo) {
                    val c = r.connector ?: continue
                    busy = "Backing up ${r.name}..."
                    if (withContext(Dispatchers.IO) {
                            runCatching { HubClient(settings.hub).upload(r.platform, r.hubId, r.name, settings.device, c.pack(r.gameId)) }.isSuccess
                        }) ok++
                }
                busy = null
                message = if (ok == todo.size) Message(true, "All backed up", "$ok save${if (ok == 1) "" else "s"} uploaded to the hub.")
                else Message(false, "Some saves didn't upload", "$ok of ${todo.size} uploaded. Check that the hub is running and try again.")
                refresh()
            }
        }
    }

    // ------------------------------------------------------------ Updates

    fun appVersion(): String = runCatching {
        val app = getApplication<Application>()
        app.packageManager.getPackageInfo(app.packageName, 0).versionName ?: "0"
    }.getOrDefault("0")

    /** Themes: the list to pick from (null = window closed) and the one in use on this device. */
    var themes by mutableStateOf<List<Themes.Theme>?>(null)
    var themeName by mutableStateOf(Themes.DEFAULT.name); private set

    // (after the line above, so the saved theme's name isn't overwritten by the default)
    init { loadSavedTheme(); loadPicture() }

    private suspend fun refreshSeasonTheme() {
        val cur = Themes.parseLine(settings.theme) ?: return
        if (cur.name != Themes.AUTO) return
        val fresh = withContext(Dispatchers.IO) { runCatching { Themes.load(settings.hub) }.getOrNull() }
            ?.firstOrNull { it.name == Themes.AUTO } ?: return
        if (fresh.line() != settings.theme) withContext(Dispatchers.Main) { useTheme(fresh) }
    }

    private fun loadSavedTheme() {
        val t = Themes.parseLine(settings.theme) ?: return
        C.apply(t)
        themeName = t.name
    }

    // Your own background picture: a copy kept in the app's files, shown on both screens.
    private val pictureFile get() = java.io.File(getApplication<Application>().filesDir, "background-picture")

    private fun loadPicture() {
        C.PictureDim = settings.pictureDim
        viewModelScope.launch {
            C.Picture = withContext(Dispatchers.IO) { decodePicture(pictureFile) }
        }
    }

    /** The picture, made small enough for the screen (big photos would use lots of memory). */
    private fun decodePicture(f: java.io.File): androidx.compose.ui.graphics.ImageBitmap? = try {
        if (!f.exists()) null else {
            val o = android.graphics.BitmapFactory.Options().apply { inJustDecodeBounds = true }
            android.graphics.BitmapFactory.decodeFile(f.path, o)
            var sample = 1
            while (o.outWidth / (sample * 2) >= 1920 || o.outHeight / (sample * 2) >= 1920) sample *= 2
            android.graphics.BitmapFactory.decodeFile(f.path, android.graphics.BitmapFactory.Options().apply { inSampleSize = sample })
                ?.asImageBitmap()
        }
    } catch (e: Throwable) { null }

    /** A picture from the gallery becomes the background on this device. */
    fun usePicture(uri: Uri) {
        viewModelScope.launch {
            val pic = withContext(Dispatchers.IO) {
                try {
                    val tmp = java.io.File(pictureFile.path + ".new")
                    getApplication<Application>().contentResolver.openInputStream(uri)?.use { i -> tmp.outputStream().use { i.copyTo(it) } }
                    decodePicture(tmp)?.also { tmp.renameTo(pictureFile) } ?: run { tmp.delete(); null }
                } catch (e: Exception) { null }
            }
            if (pic != null) { C.Picture = pic; toast = "Background picture set" }
            else toast = "Couldn't open that picture"
        }
    }

    fun removePicture() {
        C.Picture = null
        pictureFile.delete()
    }

    fun setPictureDim(v: Int) {
        C.PictureDim = v.coerceIn(0, 85)
        settings.pictureDim = C.PictureDim
    }

    fun openThemes() {
        if (busy != null) return
        viewModelScope.launch {
            busy = "Loading themes..."
            themes = withContext(Dispatchers.IO) { Themes.load(settings.hub) }
            busy = null
        }
    }

    fun useTheme(t: Themes.Theme) {
        C.apply(t)
        themeName = t.name
        settings.theme = if (t == Themes.DEFAULT) "" else t.line()
    }

    /** A pasted theme code: use it right away. False if it isn't a theme code. */
    fun useThemeCode(code: String): Boolean {
        val t = Themes.parseCode(code) ?: return false
        useTheme(t)
        themes = themes?.let { list -> list.filterNot { it.name == t.name && it.source == "code" } + t }
        toast = "Now using ${t.name}"
        return true
    }

    /** What's new: the changelog, shown in its own window. Null = closed. */
    var whatsNew by mutableStateOf<List<WhatsNew.Version>?>(null)

    fun openWhatsNew() {
        if (busy != null) return
        viewModelScope.launch {
            busy = "Loading what's new..."
            val r = withContext(Dispatchers.IO) { runCatching { WhatsNew.load(settings.hub) } }
            busy = null
            r.onSuccess { whatsNew = it }
                .onFailure { message = Message(false, "What's new", it.message ?: "Couldn't load the list of changes.") }
        }
    }

    /** "Check for updates" in Settings: ask the hub, or GitHub if the hub isn't reachable, right now. */
    fun checkForUpdates() {
        if (busy != null) return
        viewModelScope.launch {
            busy = "Checking for updates..."
            val found = withContext(Dispatchers.IO) {
                runCatching { HubClient(settings.hub).checkUpdate("android", appVersion()) }.getOrNull()?.let { it to null }
                    ?: runCatching { GitHubUpdates.check(appVersion()) }.getOrNull()?.let { it.version to it.apkUrl }
            }
            busy = null
            if (found != null) {
                updateVersion = found.first
                updateApkUrl = found.second
                message = Message(true, "SaveRelay ${found.first} is available", "Tap Update to install it.", "Update") { installUpdate() }
            } else {
                message = Message(true, "You're up to date", "SaveRelay ${appVersion()} is the newest version.")
            }
        }
    }

    /** Download the new APK (through the hub, or straight from GitHub) and hand it to Android's installer. */
    fun installUpdate() {
        val app = getApplication<Application>()
        if (android.os.Build.VERSION.SDK_INT >= 26 && !app.packageManager.canRequestPackageInstalls()) {
            message = Message(true, "One-time permission",
                "Android needs your OK for SaveRelay to install its own updates. Turn on \"Allow from this source\", " +
                    "then come back and tap Update again.", "Open settings") {
                launch(Intent(android.provider.Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                    Uri.parse("package:${app.packageName}")))
            }
            return
        }
        viewModelScope.launch {
            busy = "Downloading SaveRelay ${updateVersion ?: ""}..."
            val file = withContext(Dispatchers.IO) {
                runCatching {
                    val dir = java.io.File(app.cacheDir, "updates").apply { mkdirs() }
                    val f = java.io.File(dir, "SaveRelay-update.apk")
                    val direct = updateApkUrl
                    f.writeBytes(if (direct != null) GitHubUpdates.download(direct) else HubClient(settings.hub).downloadUpdate("android"))
                    f
                }
            }
            busy = null
            file.onSuccess { f ->
                val uri = androidx.core.content.FileProvider.getUriForFile(app, "${app.packageName}.updates", f)
                val intent = Intent(Intent.ACTION_VIEW).setDataAndType(uri, "application/vnd.android.package-archive")
                    .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_ACTIVITY_NEW_TASK)
                if (!launch(intent)) message = Message(false, "Update failed", "Couldn't open the installer.")
            }.onFailure { message = Message(false, "Update failed", it.message ?: "Couldn't download the update.") }
        }
    }

    // ------------------------------------------------------------ Play

    fun canPlay(row: GameRow): Boolean {
        val pkg = row.connector?.launchPackage ?: return false
        return getApplication<Application>().packageManager.getLaunchIntentForPackage(pkg) != null
    }

    /** Play: make sure the newest save is in place, open the emulator, upload when you come back. */
    fun play(row: GameRow) {
        val c = row.connector ?: return
        val intent = c.launchPackage?.let { getApplication<Application>().packageManager.getLaunchIntentForPackage(it) }
        if (intent == null) {
            toast = "${c.label} isn't installed"
            return
        }
        if (row.state == SyncState.CONFLICT) {
            message = Message(false, "Choose first", "${row.name} changed here and on ${row.hub?.device}. " +
                "Upload or download first so you play the right save.")
            return
        }
        viewModelScope.launch {
            val needsDownload = hubState == HubState.ONLINE &&
                row.state in setOf(SyncState.HUB_NEWER, SyncState.HUB_ONLY, SyncState.SENT_TO_YOU)
            if (needsDownload) {
                busy = "Getting the newest save..."
                val ok = withContext(Dispatchers.IO) {
                    runCatching {
                        val tar = HubClient(settings.hub).download(row.platform, row.hubId, null, settings.device)
                        if (row.local != null) check(c.backup(row.gameId, null))
                        c.restore(row.gameId, tar)
                    }
                }
                busy = null
                if (ok.isFailure) {
                    message = Message(false, "Couldn't get the newest save", (ok.exceptionOrNull()?.message ?: "") +
                        "\nNothing was changed.")
                    return@launch
                }
            }
            playSession = row.key to System.currentTimeMillis() / 1000
            if (!launch(intent)) { playSession = null; toast = "Couldn't open ${c.label}" }
        }
    }

    /** Back from playing: log the play time and upload the new progress. */
    private fun finishPlaySession() {
        val (key, start) = playSession ?: return
        playSession = null
        val row = rows.firstOrNull { it.key == key } ?: return
        val seconds = System.currentTimeMillis() / 1000 - start
        if (seconds < 20) return   // just bounced back
        viewModelScope.launch {
            withContext(Dispatchers.IO) {
                runCatching { HubClient(settings.hub).playtime(row.platform, row.hubId, settings.device, start, seconds) }
            }
            val changed = row.state == SyncState.LOCAL_NEWER || row.state == SyncState.LOCAL_ONLY
            if (changed && settings.uploadAfterPlaying && hubState == HubState.ONLINE) {
                val c = row.connector ?: return@launch
                busy = "Saving your progress to the hub..."
                val r = withContext(Dispatchers.IO) {
                    runCatching { HubClient(settings.hub).upload(row.platform, row.hubId, row.name, settings.device, c.pack(row.gameId)) }
                }
                busy = null
                toast = if (r.isSuccess) "Progress saved to the hub (${formatDuration(seconds)} played)"
                else "Couldn't upload your progress - tap Upload to try again"
                refresh()
            } else if (seconds >= 60) {
                toast = "${formatDuration(seconds)} played"
            }
        }
    }

    /**
     * Saves you changed on this device (played from the home screen or the emulator itself, not
     * with Play) go up to the hub by themselves when you come back to SaveRelay. Only games that
     * are already on the hub: saves that changed in two places are left for you to choose.
     */
    private fun autoUpload() {
        if (!settings.uploadAfterPlaying || hubState != HubState.ONLINE) return
        val todo = rows.filter { it.state == SyncState.LOCAL_NEWER && it.connector != null }
        if (todo.isEmpty()) return
        viewModelScope.launch {
            var done = 0
            for (r in todo) {
                val c = r.connector ?: continue
                busy = "Saving ${r.name} to the hub..."
                val ok = withContext(Dispatchers.IO) {
                    runCatching { HubClient(settings.hub).upload(r.platform, r.hubId, r.name, settings.device, c.pack(r.gameId)) }.isSuccess
                }
                if (ok) done++
            }
            busy = null
            if (done > 0) {
                toast = if (done == 1) "New progress in ${todo.first().name} saved to the hub" else "New progress in $done games saved to the hub"
                refresh()
            } else toast = "Couldn't upload your new progress - tap Upload to try again"
        }
    }

    /** Saves sent to this device get installed by themselves - unless you've played since.
     *  Returns true if it found saves to install (and is installing them). */
    private fun autoInstall(): Boolean {
        val todo = rows.filter { r ->
            val hub = r.hub
            val local = r.local
            hub != null && hub.forMe && r.connector != null &&
                (local == null || r.state == SyncState.SENT_TO_YOU && hub.time >= local.lastModified - 60)
        }
        if (todo.isEmpty()) return false
        viewModelScope.launch {
            var done = 0
            for (r in todo) {
                val c = r.connector ?: continue
                busy = "Installing ${r.name}..."
                val ok = withContext(Dispatchers.IO) {
                    runCatching {
                        val tar = HubClient(settings.hub).download(r.platform, r.hubId, null, settings.device)
                        if (r.local != null) check(c.backup(r.gameId, null))
                        c.restore(r.gameId, tar)
                    }.isSuccess
                }
                if (ok) done++
            }
            busy = null
            if (done > 0) {
                toast = if (done == 1) "${todo.first().name} was sent here and is ready to play" else "$done saves were sent here and are ready to play"
                refresh()
            }
        }
        return true
    }

    /** Controller buttons (used for the Thor's top screen and any gamepad). Returns true if handled. */
    fun onKey(key: String): Boolean {
        sendTo?.let { s ->
            when (key) {
                "up" -> sendTo = s.copy(selected = maxOf(0, s.selected - 1))
                "down" -> sendTo = s.copy(selected = minOf(s.options.size - 1, s.selected + 1))
                "a" -> confirmSendTo()
                "b" -> sendTo = null
                else -> return false
            }
            return true
        }
        confirm?.let { c ->
            when (key) {
                "a" -> { confirm = null; c.action() }
                "b" -> confirm = null
                else -> return false
            }
            return true
        }
        if (message != null) {
            if (key == "a" || key == "b") { message = null; return true }
            return false
        }
        if (busy != null || showSettings) return false
        val list = visibleRows()
        val i = list.indexOfFirst { it.key == selected?.key }.coerceAtLeast(0)
        when (key) {
            "up" -> list.getOrNull(i - 1)?.let { select(it) }
            "down" -> list.getOrNull(i + 1)?.let { select(it) }
            "x" -> selected?.let { if (it.local != null && hubState == HubState.ONLINE) askUpload(it) }
            "y" -> selected?.let { if (it.hub != null && hubState == HubState.ONLINE) askDownload(it) }
            "start" -> selected?.let { if (canPlay(it)) play(it) }
            "a" -> selected?.let {
                if (hubState != HubState.ONLINE) return true
                when (it.state) {
                    SyncState.HUB_NEWER, SyncState.HUB_ONLY, SyncState.SENT_TO_YOU -> askDownload(it)
                    SyncState.LOCAL_ONLY, SyncState.LOCAL_NEWER -> askUpload(it)
                    SyncState.IN_SYNC -> { toast = "Already in sync" }
                    SyncState.CONFLICT -> askUpload(it)
                }
            }
            else -> return false
        }
        return true
    }

    /** Both saves side by side, so it's easy to pick the right one. */
    private fun compare(dev: String, time: Long, v: Int, row: GameRow): String =
        "From $dev:  saved ${formatAgo(time)}  (v$v)\n" +
            "This device:  saved ${row.local?.let { formatAgo(it.lastModified) } ?: "never"}" +
            (if (row.playSeconds >= 60) "  ·  ${formatDuration(row.playSeconds)} played" else "")

    private fun regionNote(row: GameRow) =
        if (row.otherRegion) "\n\nThe hub's save is from another region's copy of ${row.name} " +
            "(${row.hubId}). It goes into your copy here (${row.gameId})." else ""

    fun askDownload(row: GameRow, version: HubVersion? = null) {
        val h = row.hub ?: return
        val v = version?.id ?: h.version
        val dev = version?.device ?: h.device
        val time = version?.time ?: h.time
        val conflict = row.state == SyncState.CONFLICT && version == null
        val body = when {
            conflict -> "You played ${row.name} here and on $dev since you last synced. Downloading replaces " +
                "this device's progress with $dev's.\n\n" + compare(dev, time, v, row) + "\n\nYour current save is backed up first."
            row.local != null -> "Replace the ${row.name} save in ${row.connector?.label} with the newer one.\n\n" +
                compare(dev, time, v, row) + "\n\nYour current save is backed up first."
            else -> "Put version $v of ${row.name} from $dev into ${row.connector?.label}."
        } + "\n\nClose ${row.connector?.label ?: "the emulator"} first (swipe it away in recent apps), " +
            "or it may write the old save back when you quit."
        confirm = Confirm(if (conflict) "Replace your progress?" else "Download save?", body + regionNote(row), "Download") { download(row, version?.id) }
    }

    private fun upload(row: GameRow, dest: Destination, label: String = "", force: Boolean = false) {
        val c = row.connector ?: return
        if (busy != null) return   // one transfer at a time
        viewModelScope.launch {
            busy = if (dest.id.isEmpty()) "Uploading ${row.name}..." else "Sending ${row.name} to ${dest.label}..."
            val result = withContext(Dispatchers.IO) {
                runCatching {
                    HubClient(settings.hub).upload(row.platform, row.hubId, row.name, settings.device, c.pack(row.gameId),
                        dest.id, label, force)
                }
            }
            busy = null
            val err = result.exceptionOrNull()?.message ?: ""
            if (err.startsWith("CONFLICT|")) {
                // Another device uploaded since this one last synced - let the player decide.
                val f = err.split('|')
                val who = f.getOrElse(2) { "another device" }
                val ver = f.getOrElse(1) { "?" }
                val time = f.getOrElse(3) { "0" }.toLongOrNull() ?: 0L
                confirm = Confirm("Both changed",
                    "$who uploaded a different ${row.name} save (v$ver, ${formatAgo(time)}) since this device last synced.\n" +
                        "Keep this device's save? The other one stays on the hub - you can restore it from the history.\n\n" +
                        "Not sure? Open the hub on your PC to compare both side by side and pick one.",
                    "Keep this one") { upload(row, dest, label, force = true) }
                return@launch
            }
            result.onSuccess {
                toast = if (dest.id.isEmpty()) "Uploaded ${row.name} (v$it)" else "Sent ${row.name} to ${dest.label}"
                refresh()
            }
                .onFailure { message = Message(false, "Upload failed", it.message ?: "Something went wrong.") }
        }
    }

    private fun download(row: GameRow, version: Int?) {
        val c = row.connector ?: return
        if (busy != null) return   // one transfer at a time
        viewModelScope.launch {
            busy = "Downloading ${row.name}..."
            val result = withContext(Dispatchers.IO) {
                runCatching {
                    val tar = HubClient(settings.hub).download(row.platform, row.hubId, version, settings.device)
                    if (row.local != null) {
                        busy = "Backing up your current save..."
                        check(c.backup(row.gameId, null)) { "Couldn't back up the current save, so nothing was changed." }
                    }
                    busy = "Writing the save..."
                    c.restore(row.gameId, tar)
                }
            }
            busy = null
            result.onSuccess {
                val launch = c.launchPackage?.let { pkg ->
                    getApplication<Application>().packageManager.getLaunchIntentForPackage(pkg)
                }
                message = Message(true, "Save downloaded",
                    "${row.name} is ready to play in ${c.label}. Every file was checked after writing." +
                        (c.lastWrite?.let { "\n\nSaved to: $it" } ?: "") +
                        if (row.local != null) "\nYour old save is in the \"SaveRelay backups\" folder." else "",
                    actionLabel = if (launch != null) "Play in ${c.label}" else null,
                    action = launch?.let { intent ->
                        {
                            launch(intent)
                            Unit
                        }
                    })
                refresh()
            }.onFailure { message = Message(false, "Download failed", it.message ?: "Something went wrong.") }
        }
    }
}

fun formatAgo(t: Long): String {
    if (t <= 0) return "unknown"
    val d = maxOf(0L, System.currentTimeMillis() / 1000 - t)
    return when {
        d < 60 -> "just now"
        d < 3600 -> "${d / 60} min ago"
        d < 86400 -> "${d / 3600} h ago"
        d < 86400 * 7 -> "${d / 86400} day${if (d / 86400 == 1L) "" else "s"} ago"
        else -> java.text.SimpleDateFormat("MMM d, yyyy", java.util.Locale.getDefault()).format(java.util.Date(t * 1000))
    }
}

fun formatDuration(sec: Long): String {
    if (sec < 60) return "under a minute"
    val h = sec / 3600
    val m = (sec % 3600) / 60
    return when {
        h == 0L -> "$m min"
        m == 0L -> "$h h"
        else -> "$h h $m min"
    }
}
