package app.saverelay.ui

import android.net.Uri
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.systemBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.spring
import androidx.compose.animation.core.tween
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.animateColorAsState
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.scale
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.platform.LocalUriHandler
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.saverelay.data.FOLDER_SYSTEMS
import app.saverelay.data.PLATFORM_NAMES
import kotlinx.coroutines.delay

/** Single screen (phones, tablets, or the Thor with dual-screen mode off). */
@Composable
fun App(vm: AppViewModel) {
    if (vm.dualScreen) {
        TopScreen(vm)
        return
    }
    Box(Modifier.fillMaxSize().background(C.Bg)) {
        GameGlow(vm.selected)
        ThemePicture()
        ThemePattern(if (C.Picture != null) "none" else C.Pattern)
        ThemeEffect()
    }
    Box(Modifier.fillMaxSize().systemBarsPadding()) {
        Column(Modifier.fillMaxSize().padding(horizontal = 24.dp)) {
            Header(vm)
            if (vm.showSettings) SettingsScreen(vm) else Home(vm)
        }
        Overlays(vm)
    }
}

/** Dialogs, drawn inside the window (so they appear on whichever screen you're touching). */
@Composable
fun Overlays(vm: AppViewModel) {
    vm.sendTo?.let { SendToDialog(vm, it) }
    vm.busy?.let { BusyDialog(it) }
    vm.confirm?.let { c ->
        ConfirmDialog(c, onCancel = { vm.confirm = null }, onOk = { vm.confirm = null; c.action() })
    }
    vm.message?.let { m -> MessageDialog(m) { vm.message = null } }
    vm.whatsNew?.let { WhatsNewDialog(it) { vm.whatsNew = null } }
    vm.themes?.let { ThemesDialog(vm, it) }
    Toast(vm)
}

// ---------------------------------------------------------------- header

@Composable
internal fun Header(vm: AppViewModel) {
    Row(Modifier.fillMaxWidth().padding(vertical = 18.dp), verticalAlignment = Alignment.CenterVertically) {
        Logo(42.dp)
        Spacer(Modifier.width(14.dp))
        Text("SaveRelay", style = T.title)
        Spacer(Modifier.width(10.dp))
        Text("for Android", style = T.muted.copy(color = C.Faint))
        Spacer(Modifier.weight(1f))
        val (label, color) = when (vm.hubState) {
            HubState.ONLINE -> "Hub connected  ${vm.hubAddress}" to C.Green
            HubState.OFFLINE -> vm.hubError?.takeUnless { it.startsWith("Can't reach") }
                ?.let { "Hub: ${it.take(40)}" to C.Red } ?: ("Hub offline  ${vm.hubAddress}" to C.Red)
            HubState.NOT_SET -> "No hub set" to C.Amber
            HubState.CHECKING -> "Looking for hub..." to C.Muted
        }
        val pill = RoundedCornerShape(50)
        Row(
            Modifier.clip(pill).background(C.Surface).focusRing(pill)
                .clickable { vm.showSettings = !vm.showSettings }
                .padding(horizontal = 14.dp, vertical = 9.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Box(Modifier.size(9.dp).clip(CircleShape).background(color))
            Spacer(Modifier.width(9.dp))
            Text(label, style = T.small.copy(color = C.Text), maxLines = 1)
        }
        Spacer(Modifier.width(10.dp))
        Btn(if (vm.showSettings) "Done" else "Settings") { vm.showSettings = !vm.showSettings }
    }
}

// ---------------------------------------------------------------- home

@Composable
private fun Home(vm: AppViewModel) {
    if (!vm.hasConnectors) {
        Welcome(vm)
        return
    }
    val platforms = vm.rows.map { it.platform }.distinct()
    Column(Modifier.fillMaxSize()) {
        UpdateBanner(vm)
        vm.nowPlaying.firstOrNull()?.let { (device, game, start) ->
            Row(
                Modifier.fillMaxWidth().padding(bottom = 12.dp).clip(rc(14))
                    .background(C.Green.copy(alpha = 0.10f)).padding(horizontal = 14.dp, vertical = 10.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Box(Modifier.size(9.dp).clip(CircleShape).background(C.Green))
                Spacer(Modifier.width(10.dp))
                Text("Now playing on $device: ", style = T.small.copy(color = C.Green, fontWeight = FontWeight.SemiBold))
                Text(game, style = T.body, maxLines = 1, overflow = TextOverflow.Ellipsis, modifier = Modifier.weight(1f))
                val mins = (System.currentTimeMillis() / 1000 - start)
                Text(if (mins >= 60) formatDuration(mins) else "just started", style = T.small)
            }
        }
        Row(Modifier.fillMaxWidth().padding(bottom = 12.dp), verticalAlignment = Alignment.CenterVertically) {
            Row(Modifier.weight(1f).horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                if (platforms.size > 1) {
                    FilterChip("All", vm.filter == "all") { vm.filter = "all" }
                    platforms.forEach { p -> FilterChip(PLATFORM_NAMES[p] ?: p, vm.filter == p) { vm.filter = p } }
                }
            }
            val n = vm.unsyncedCount
            if (n > 0 && vm.hubState == HubState.ONLINE) FilterChip("Back up all ($n)", false) { vm.askBackupAll() }
        }
        BoxWithConstraints(Modifier.fillMaxSize()) {
            val wide = maxWidth >= 720.dp
            var detailOpen by remember { mutableStateOf(false) }
            if (wide) {
                Row(Modifier.fillMaxSize()) {
                    GameList(vm, Modifier.weight(0.58f)) { vm.select(it) }
                    Spacer(Modifier.width(16.dp))
                    DetailPanel(vm, Modifier.weight(0.42f).fillMaxHeight())
                }
            } else if (detailOpen && vm.selected != null) {
                BackHandler { detailOpen = false }
                DetailPanel(vm, Modifier.fillMaxSize())
            } else {
                GameList(vm, Modifier.fillMaxSize()) { vm.select(it); detailOpen = true }
            }
        }
    }
}

@Composable
private fun FilterChip(text: String, on: Boolean, onClick: () -> Unit) {
    val shape = RoundedCornerShape(50)
    Box(
        Modifier.clip(shape).background(if (on) C.Accent else C.Surface).focusRing(shape)
            .clickable(onClick = onClick).padding(horizontal = 16.dp, vertical = 8.dp),
    ) {
        Text(text, color = if (on) Color.White else C.Muted, fontSize = 14.sp, fontWeight = FontWeight.SemiBold)
    }
}

@Composable
internal fun GameList(vm: AppViewModel, modifier: Modifier, onPick: (GameRow) -> Unit) {
    val rows = vm.visibleRows()
    if (vm.rows.isEmpty() || (rows.isEmpty() && vm.groups() == null)) {
        Box(modifier.clip(rc(20)).background(C.Surface), contentAlignment = Alignment.Center) {
            Column(horizontalAlignment = Alignment.CenterHorizontally) {
                if (vm.loading) CircularProgressIndicator(color = C.Accent)
                else {
                    Text("No saves found", style = T.h2)
                    Spacer(Modifier.height(6.dp))
                    Text("Play a game and save once, then refresh.", style = T.muted)
                    Spacer(Modifier.height(16.dp))
                    Btn("Refresh") { vm.refresh() }
                }
            }
        }
        return
    }
    val groups = vm.groups()
    LazyColumn(modifier, verticalArrangement = Arrangement.spacedBy(8.dp)) {
        if (groups == null) items(rows, key = { it.key }) { row -> GameListRow(vm, row, onPick) }
        else groups.forEach { g ->
            item(key = "group-${g.platform}") { GroupHeader(vm, g) }
            items(g.rows, key = { it.key }) { row -> GameListRow(vm, row, onPick) }
        }
        item { Spacer(Modifier.height(16.dp)) }
    }
}

@Composable
private fun GameListRow(vm: AppViewModel, row: GameRow, onPick: (GameRow) -> Unit) {
    val selected = row.key == vm.selected?.key
    val shape = rc(16)
    // The selected row lights up smoothly and its game art grows a little.
    val bg by animateColorAsState(if (selected) C.Surface2 else C.Surface.copy(alpha = 0.92f), tween(180), label = "row")
    val tint by animateFloatAsState(if (selected) 0.16f else 0f, tween(220), label = "tint")
    val grow by animateFloatAsState(if (selected) 1.1f else 1f, spring(dampingRatio = 0.55f, stiffness = 500f), label = "grow")
    Row(
        Modifier.fillMaxWidth().clip(shape).background(bg)
            .background(Brush.horizontalGradient(listOf(C.Accent.copy(alpha = tint), Color.Transparent)))
            .focusRing(shape, selected).clickable { onPick(row) }.padding(12.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Box(Modifier.scale(grow)) { GameTile(row.name, row.gameId, row.icon, 48.dp) }
        Spacer(Modifier.width(14.dp))
        Column(Modifier.weight(1f)) {
            Text(row.name, style = T.body.copy(fontWeight = FontWeight.SemiBold, fontSize = 17.sp),
                maxLines = 1, overflow = TextOverflow.Ellipsis)
            val where = (PLATFORM_NAMES[row.platform] ?: row.platform) + "  -  " +
                (row.local?.let { "saved ${formatAgo(it.lastModified)}" } ?: "not on this device yet")
            Text(where, style = T.small, maxLines = 1)
        }
        Spacer(Modifier.width(10.dp))
        val (label, color) = stateLabel(row.state)
        Chip(label, color)
    }
}

/** Each console's colour, the same as on the hub. */
internal val PLATFORM_COLOURS = mapOf(
    "wiiu" to Color(0xFF38BDF8), "x360" to Color(0xFF4ADE80), "ps3" to Color(0xFFA78BFA), "ps4" to Color(0xFF60A5FA),
    "gc" to Color(0xFFC084FC), "wii" to Color(0xFFE2E8F0), "psp" to Color(0xFF94A3B8), "3ds" to Color(0xFFF87171),
    "switch" to Color(0xFFFB7185), "pc" to Color(0xFFFBBF24), "retroarch" to Color(0xFFF472B6), "vita" to Color(0xFF818CF8),
)

/** A console's heading in the game list: tap it to fold that console's games away. */
@Composable
internal fun GroupHeader(vm: AppViewModel, g: AppViewModel.Group, compact: Boolean = false) {
    val colour = PLATFORM_COLOURS[g.platform] ?: C.Accent
    val open = g.platform !in vm.folded
    val turn by animateFloatAsState(if (open) 0f else -90f, tween(200), label = "chev")
    val shape = rc(12)
    Row(
        Modifier.fillMaxWidth().clip(shape).focusRing(shape).clickable { vm.toggleFold(g.platform) }
            .padding(horizontal = 6.dp, vertical = if (compact) 4.dp else 8.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Box(Modifier.size(10.dp).clip(CircleShape).background(colour))
        Spacer(Modifier.width(10.dp))
        Text(PLATFORM_NAMES[g.platform] ?: g.platform,
            style = T.body.copy(fontWeight = FontWeight.Bold, fontSize = if (compact) 15.sp else 17.sp))
        Spacer(Modifier.width(8.dp))
        Text(if (g.count == 1) "1 game" else "${g.count} games", style = T.small)
        Spacer(Modifier.weight(1f))
        Text("\u25BE", color = C.Muted, fontSize = 16.sp, modifier = Modifier.graphicsLayer { rotationZ = turn })
    }
}

@Composable
internal fun DetailPanel(vm: AppViewModel, modifier: Modifier) {
    val row = vm.selected ?: return
    val hubOk = vm.hubState == HubState.ONLINE
    Column(modifier.clip(rc(20)).background(C.Surface).padding(22.dp)) {
        Column(Modifier.weight(1f).verticalScroll(rememberScrollState())) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                GameTile(row.name, row.gameId, row.icon, 72.dp)
                Spacer(Modifier.width(16.dp))
                Column {
                    Text(row.gameId, style = T.small.copy(color = C.Faint))
                    Spacer(Modifier.height(8.dp))
                    val (label, color) = stateLabel(row.state)
                    Chip(label, color)
                }
            }
            Spacer(Modifier.height(14.dp))
            Text(row.name, style = T.h2.copy(fontSize = 21.sp), maxLines = 2, overflow = TextOverflow.Ellipsis)

            SectionLabel("On this device")
            if (row.local != null) {
                KV("Last saved", formatAgo(row.local.lastModified))
                KV("Emulator", row.connector?.label ?: "-")
            } else Text("Not here yet - download it from the hub.", style = T.muted)

            if (row.playSeconds >= 60) KV("Played", formatDuration(row.playSeconds))
            SectionLabel("On the hub")
            if (row.hub != null) {
                KV("Uploaded", formatAgo(row.hub.time))
                KV("Version", "v${row.hub.version} from ${row.hub.device}")
            } else Text(if (hubOk) "Not uploaded yet" else "Hub not connected", style = T.muted)

            if (vm.versions.size > 1) {
                SectionLabel("Older versions")
                vm.versions.drop(1).take(6).forEach { v ->
                    val shape = rc(12)
                    Row(
                        Modifier.fillMaxWidth().padding(vertical = 3.dp).clip(shape).focusRing(shape)
                            .clickable(enabled = hubOk) { vm.askDownload(row, v) }.padding(horizontal = 12.dp, vertical = 10.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Text("v${v.id}", style = T.body.copy(fontWeight = FontWeight.SemiBold), modifier = Modifier.width(48.dp))
                        Column(Modifier.weight(1f)) {
                            if (v.label.isNotEmpty()) Text(v.label, style = T.body.copy(color = C.Amber), maxLines = 1,
                                overflow = TextOverflow.Ellipsis)
                            Text("${formatAgo(v.time)} from ${v.device}", style = T.muted, maxLines = 1)
                        }
                        Text("Restore", style = T.small.copy(color = C.Accent, fontWeight = FontWeight.SemiBold))
                    }
                }
            }
        }
        Spacer(Modifier.height(14.dp))
        if (vm.canPlay(row)) {
            Btn("Play in ${row.connector?.label}", Modifier.fillMaxWidth(), primary = row.state != SyncState.CONFLICT) { vm.play(row) }
            Spacer(Modifier.height(10.dp))
        }
        Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            val st = row.state
            Btn("Upload", Modifier.weight(1f), primary = st == SyncState.LOCAL_ONLY || st == SyncState.LOCAL_NEWER,
                enabled = hubOk && row.local != null) { vm.askUpload(row) }
            Btn("Download", Modifier.weight(1f), primary = st == SyncState.HUB_NEWER || st == SyncState.HUB_ONLY,
                enabled = hubOk && row.hub != null) { vm.askDownload(row) }
        }
    }
}

@Composable
internal fun UpdateBanner(vm: AppViewModel) {
    val v = vm.updateVersion ?: return
    Row(
        Modifier.fillMaxWidth().padding(bottom = 12.dp).clip(rc(14))
            .background(C.Accent.copy(alpha = 0.14f)).padding(horizontal = 14.dp, vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text("SaveRelay $v is available", style = T.body.copy(fontWeight = FontWeight.SemiBold), modifier = Modifier.weight(1f))
        Btn("Update", primary = true) { vm.installUpdate() }
    }
}

// ---------------------------------------------------------------- first run

@Composable
private fun Welcome(vm: AppViewModel) {
    val cemuPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri: Uri? ->
        uri?.let { vm.setCemuRoot(it) }
    }
    Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
        Column(
            Modifier.widthIn(max = 620.dp).clip(rc(24)).background(C.Surface).padding(32.dp)
                .verticalScroll(rememberScrollState()),
        ) {
            Text("Let's find your saves", style = T.title)
            Spacer(Modifier.height(8.dp))
            Text("Tell SaveRelay where your emulators keep their saves. You can add more later in Settings.", style = T.muted)
            Spacer(Modifier.height(22.dp))
            StepRow("1", "In Cemu, open Settings > General > Data storage and choose a custom root folder (for example CEMU on your SD card).")
            StepRow("2", "Tap the button below and pick that same folder.")
            Spacer(Modifier.height(20.dp))
            Btn("Pick the Cemu folder", Modifier.fillMaxWidth(), primary = true) { cemuPicker.launch(null) }
            Spacer(Modifier.height(10.dp))
            Btn("Other emulators (Settings)", Modifier.fillMaxWidth()) { vm.showSettings = true }
        }
    }
}

@Composable
private fun StepRow(n: String, text: String) {
    Row(Modifier.padding(vertical = 6.dp)) {
        Box(Modifier.size(28.dp).clip(CircleShape).background(C.Surface2), contentAlignment = Alignment.Center) {
            Text(n, style = T.small.copy(color = C.Text, fontWeight = FontWeight.Bold))
        }
        Spacer(Modifier.width(12.dp))
        Text(text, style = T.body, modifier = Modifier.padding(top = 3.dp))
    }
}

// ---------------------------------------------------------------- settings

@Composable
internal fun SettingsScreen(vm: AppViewModel) {
    var hub by remember { mutableStateOf(vm.hubAddress) }
    var device by remember { mutableStateOf(vm.settings.device) }
    var status by remember { mutableStateOf<String?>(null) }
    var pendingSystem by remember { mutableStateOf<Pair<String, String>?>(null) }
    val cemuPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri: Uri? ->
        uri?.let { vm.setCemuRoot(it) }
    }
    val folderPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri: Uri? ->
        val sys = pendingSystem
        if (uri != null && sys != null) vm.addFolder(uri, sys.first, sys.second)
        pendingSystem = null
    }
    BackHandler { vm.showSettings = false }

    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState())) {
        Card {
            Text("Hub", style = T.h2)
            Text("The address shown in the SaveRelay Hub window on your PC.", style = T.muted)
            Spacer(Modifier.height(14.dp))
            Row(verticalAlignment = Alignment.CenterVertically) {
                Field(hub, { hub = it }, "192.168.1.20:8642", Modifier.weight(1f), KeyboardType.Uri)
                Spacer(Modifier.width(10.dp))
                Btn("Find automatically") {
                    status = "Searching your network..."
                    vm.discover { found ->
                        if (found != null) { hub = found; status = "Found a hub at $found" }
                        else status = "No hub found. Is it running on your PC?"
                    }
                }
                Spacer(Modifier.width(10.dp))
                Btn("Save", primary = true) { vm.setHub(hub); status = "Saved" }
            }
            status?.let { Text(it, style = T.small, modifier = Modifier.padding(top = 8.dp)) }
        }

        Card {
            Text("This device", style = T.h2)
            Text("Shown on the hub next to saves you upload.", style = T.muted)
            Spacer(Modifier.height(14.dp))
            Row(verticalAlignment = Alignment.CenterVertically) {
                Field(device, { device = it }, "ayn-thor", Modifier.weight(1f), KeyboardType.Text)
                Spacer(Modifier.width(10.dp))
                Btn("Save", primary = true) { vm.settings.device = device }
            }
        }

        Card {
            Text("Options", style = T.h2)
            Spacer(Modifier.height(8.dp))
            var auto by remember { mutableStateOf(vm.settings.autoInstall) }
            ToggleRow("Install saves sent to this device automatically",
                "Your current save is backed up first, and it's skipped if you've played since.", auto) {
                auto = it; vm.settings.autoInstall = it
            }
            var upAfter by remember { mutableStateOf(vm.settings.uploadAfterPlaying) }
            ToggleRow("Upload my progress automatically",
                "When you come back to SaveRelay after playing (with Play, or straight from the emulator), saves you changed here go up to the hub. Saves that changed in two places are left for you to choose.", upAfter) {
                upAfter = it; vm.settings.uploadAfterPlaying = it
            }
            var notify by remember { mutableStateOf(vm.settings.notifyNewSaves) }
            ToggleRow("Tell me when a new save is ready",
                "A notification when your Wii U or another device has a newer save for you (checks about every 15 minutes at home).", notify) {
                notify = it; vm.settings.notifyNewSaves = it
                app.saverelay.data.NewSaveChecker.schedule(vm.getApplication<android.app.Application>())
            }
            var dual by remember { mutableStateOf(vm.settings.dualScreen) }
            ToggleRow("Use both screens (Ayn Thor and other dual-screen devices)",
                "Game info on the top screen, touch controls on the bottom one.", dual) {
                dual = it; vm.settings.dualScreen = it; vm.onDualSettingChanged?.invoke()
            }
        }

        Card {
            Text("Emulators", style = T.h2)
            Text("Where SaveRelay looks for saves on this device.", style = T.muted)
            Spacer(Modifier.height(12.dp))
            ConnectorRow("Cemu", "Wii U", vm.settings.cemuRoot?.lastPathSegment,
                onPick = { cemuPicker.launch(null) }, onRemove = { vm.removeCemu() })
            ShizukuAppRow(vm, "XenDroid+  -  Xbox 360", "XenDroid+", vm.settings.xendroid) { vm.setXenDroid(it) }
            ShizukuAppRow(vm, "Dolphin  -  GameCube + Wii", "Dolphin", vm.settings.dolphinShizuku) { vm.setDolphin(it) }
            ShizukuAppRow(vm, "PPSSPP  -  PSP", "PPSSPP", vm.settings.ppssppShizuku) { vm.setPpsspp(it) }
            vm.settings.folders.forEach { f ->
                ConnectorRow(f.label, PLATFORM_NAMES[f.platform] ?: f.platform, Uri.parse(f.uri).lastPathSegment,
                    onPick = { pendingSystem = f.platform to f.label; folderPicker.launch(null) },
                    onRemove = { vm.removeFolder(f.platform) })
            }
            SectionLabel("Add a save folder")
            Text("For emulators that keep one save file per game (mGBA, DuckStation memory cards...). Dolphin and PPSSPP " +
                "work with Set up above, or pick their folder here if you moved it. For RetroArch, pick " +
                "its saves folder (usually RetroArch/saves): every system works, sorted by core or not.", style = T.small)
            Spacer(Modifier.height(10.dp))
            Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                FOLDER_SYSTEMS.filter { s -> vm.settings.folders.none { it.platform == s.first } }.forEach { s ->
                    FilterChip("+ ${s.second}", false) { pendingSystem = s; folderPicker.launch(null) }
                }
            }
        }
        Card {
            Text("Theme", style = T.h2)
            Text("You're using ${vm.themeName}. Pick another look for this device, or paste a theme code someone shared.",
                style = T.muted)
            Spacer(Modifier.height(12.dp))
            Btn("Change theme", primary = true) { vm.openThemes() }
        }
        Card {
            Text("Updates", style = T.h2)
            Text("You're on SaveRelay ${vm.appVersion()}. SaveRelay checks by itself now and then; tap to check right now.",
                style = T.muted)
            Spacer(Modifier.height(12.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                Btn("Check for updates") { vm.checkForUpdates() }
                Btn("What's new") { vm.openWhatsNew() }
            }
        }
        Card {
            Text("Report a problem", style = T.h2)
            Text("Opens SaveRelay's bug report form on GitHub with this device and version filled in. " +
                "You check it over and press Submit yourself - nothing is sent automatically.", style = T.muted)
            Spacer(Modifier.height(12.dp))
            val uri = LocalUriHandler.current
            Btn("Report a problem") {
                val q = { s: String -> java.net.URLEncoder.encode(s, "UTF-8").replace("+", "%20") }
                uri.openUri("https://github.com/${app.saverelay.data.GitHubUpdates.REPO}/issues/new" +
                    "?template=bug_report.yml&device=${q("Ayn Thor / Android")}&version=${q(vm.appVersion())}")
            }
        }
        Text("SaveRelay ${vm.appVersion()}  -  saves never leave your home network.", style = T.small.copy(color = C.Faint),
            modifier = Modifier.padding(vertical = 18.dp))
    }
}

@Composable
private fun ToggleRow(title: String, sub: String, on: Boolean, onChange: (Boolean) -> Unit) {
    val shape = rc(14)
    Row(
        Modifier.fillMaxWidth().padding(vertical = 4.dp).clip(shape).focusRing(shape)
            .clickable { onChange(!on) }.padding(14.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Column(Modifier.weight(1f)) {
            Text(title, style = T.body.copy(fontWeight = FontWeight.SemiBold))
            Text(sub, style = T.small)
        }
        Spacer(Modifier.width(12.dp))
        Box(Modifier.size(width = 50.dp, height = 30.dp).clip(RoundedCornerShape(50)).background(if (on) C.Accent else C.Surface2)
            .padding(3.dp), contentAlignment = if (on) Alignment.CenterEnd else Alignment.CenterStart) {
            Box(Modifier.size(24.dp).clip(CircleShape).background(Color.White))
        }
    }
}

@Composable
private fun Card(content: @Composable ColumnScope.() -> Unit) {
    Column(Modifier.fillMaxWidth().padding(bottom = 14.dp).clip(rc(20)).background(C.Surface).padding(22.dp)) {
        content()
    }
}

@Composable
private fun Field(value: String, onChange: (String) -> Unit, hint: String, modifier: Modifier, type: KeyboardType) {
    OutlinedTextField(
        value, onChange, modifier, singleLine = true,
        placeholder = { Text(hint, color = C.Faint) },
        keyboardOptions = KeyboardOptions(keyboardType = type),
        shape = rc(14),
        colors = OutlinedTextFieldDefaults.colors(
            focusedBorderColor = C.Accent, unfocusedBorderColor = C.Border,
            focusedContainerColor = C.Surface2, unfocusedContainerColor = C.Surface2,
            focusedTextColor = C.Text, unfocusedTextColor = C.Text, cursorColor = C.Accent,
        ),
    )
}

@Composable
private fun ConnectorRow(name: String, system: String, folder: String?, onPick: () -> Unit, onRemove: () -> Unit) {
    Row(
        Modifier.fillMaxWidth().padding(vertical = 5.dp).clip(rc(14)).background(C.Surface2).padding(14.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Column(Modifier.weight(1f)) {
            Text("$name  -  $system", style = T.body.copy(fontWeight = FontWeight.SemiBold))
            Text(folder?.substringAfter(':')?.let { "Folder: $it" } ?: "Not set up", style = T.small, maxLines = 1,
                overflow = TextOverflow.Ellipsis)
        }
        Btn(if (folder == null) "Pick folder" else "Change", primary = folder == null, onClick = onPick)
        if (folder != null) {
            Spacer(Modifier.width(8.dp))
            Btn("Remove", onClick = onRemove)
        }
    }
}

/** Emulators that keep saves in Android/data (XenDroid+, Dolphin, PPSSPP's newer builds): no folder to
 * pick, since Android 13 hides those from apps, so SaveRelay goes through Shizuku. */
@Composable
private fun ShizukuAppRow(vm: AppViewModel, title: String, appName: String, on: Boolean, onToggle: (Boolean) -> Unit) {
    val uri = LocalUriHandler.current
    val state = vm.shizukuState
    Column(
        Modifier.fillMaxWidth().padding(vertical = 5.dp).clip(rc(14)).background(C.Surface2).padding(14.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text(title, style = T.body.copy(fontWeight = FontWeight.SemiBold))
                Text(
                    when {
                        !on -> "Not set up"
                        state == app.saverelay.data.ShizukuFiles.State.READY -> "Ready"
                        state == app.saverelay.data.ShizukuFiles.State.NEEDS_PERMISSION -> "Needs your OK in Shizuku"
                        state == app.saverelay.data.ShizukuFiles.State.NOT_RUNNING -> "Shizuku isn't running"
                        else -> "Needs the Shizuku app"
                    },
                    style = T.small,
                )
            }
            Btn(if (on) "Remove" else "Set up", primary = !on) { onToggle(!on) }
        }
        if (on && state != app.saverelay.data.ShizukuFiles.State.READY) {
            Spacer(Modifier.height(10.dp))
            Text(
                "Android 13 hides $appName's saves from other apps. Shizuku is a free app that lets SaveRelay " +
                    "reach them. After each restart of this device, open Shizuku and tap Start once.",
                style = T.small,
            )
            Spacer(Modifier.height(10.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                when (state) {
                    app.saverelay.data.ShizukuFiles.State.NOT_INSTALLED ->
                        Btn("Get Shizuku", primary = true) { uri.openUri("https://shizuku.rikka.app/download/") }
                    app.saverelay.data.ShizukuFiles.State.NOT_RUNNING ->
                        Btn("Open Shizuku", primary = true) { vm.openApp(app.saverelay.data.ShizukuFiles.PACKAGE) }
                    app.saverelay.data.ShizukuFiles.State.NEEDS_PERMISSION ->
                        Btn("Allow SaveRelay", primary = true) { vm.allowShizuku() }
                    else -> {}
                }
                Btn("Check again") { vm.checkShizuku(); vm.refresh() }
            }
        }
    }
}

// ---------------------------------------------------------------- dialogs

@Composable
private fun Scrim(onDismiss: () -> Unit, content: @Composable () -> Unit) {
    // Pop-ups fade the screen behind them and rise into place, like on the Wii U.
    val appear = remember { Animatable(0f) }
    LaunchedEffect(Unit) { appear.animateTo(1f, tween(240)) }
    Box(
        Modifier.fillMaxSize().graphicsLayer { alpha = appear.value }.background(Color(0xB0000000))
            .clickable(interactionSource = remember { MutableInteractionSource() }, indication = null, onClick = onDismiss),
        contentAlignment = Alignment.Center,
    ) {
        Box(Modifier.padding(20.dp).graphicsLayer { translationY = (1f - appear.value) * 60f }
            .clickable(interactionSource = remember { MutableInteractionSource() }, indication = null) {}) {
            content()
        }
    }
}

@Composable
private fun DialogCard(content: @Composable ColumnScope.() -> Unit) {
    Column(
        Modifier.widthIn(max = 520.dp).clip(rc(24)).background(C.Surface)
            .border(1.dp, C.Border, rc(24)).padding(28.dp),
    ) { content() }
}

@Composable
private fun BusyDialog(text: String) {
    Scrim({}) {
        DialogCard {
            Row(verticalAlignment = Alignment.CenterVertically) {
                CircularProgressIndicator(color = C.Accent, strokeWidth = 3.dp, modifier = Modifier.size(28.dp))
                Spacer(Modifier.width(18.dp))
                Text(text, style = T.h2)
            }
        }
    }
}

@Composable
private fun ConfirmDialog(c: Confirm, onCancel: () -> Unit, onOk: () -> Unit) {
    Scrim(onCancel) {
        DialogCard {
            Text(c.title, style = T.title)
            Spacer(Modifier.height(12.dp))
            Text(c.body, style = T.muted.copy(fontSize = 16.sp, lineHeight = 23.sp))
            Spacer(Modifier.height(24.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                Btn(c.ok, Modifier.weight(1f), primary = true, onClick = onOk)
                Btn("Cancel", Modifier.weight(1f), onClick = onCancel)
            }
        }
    }
}

@Composable
private fun MessageDialog(m: Message, onDismiss: () -> Unit) {
    Scrim(onDismiss) {
        DialogCard {
            val color = if (m.ok) C.Green else C.Red
            // The "done" moment: the badge draws itself (same as the Wii U), with a buzz.
            val haptics = LocalHapticFeedback.current
            LaunchedEffect(m) { if (m.ok) haptics.performHapticFeedback(HapticFeedbackType.LongPress) }
            Box(Modifier.align(Alignment.CenterHorizontally)) { DoneBadge(m.ok, m) }
            Spacer(Modifier.height(14.dp))
            Text(m.title, style = T.title, modifier = Modifier.align(Alignment.CenterHorizontally))
            Spacer(Modifier.height(10.dp))
            Text(m.body, style = T.muted.copy(fontSize = 16.sp, lineHeight = 23.sp))
            Spacer(Modifier.height(22.dp))
            val act = m.action
            if (act != null && m.actionLabel != null) {
                Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                    Btn(m.actionLabel, Modifier.weight(1f), primary = true) { onDismiss(); act() }
                    Btn("OK", Modifier.weight(1f), onClick = onDismiss)
                }
            } else {
                Btn("OK", Modifier.fillMaxWidth(), onClick = onDismiss)
            }
        }
    }
}

// ---------------------------------------------------------------- themes
// Every theme as a little picture of SaveRelay in its colours. Tap one to use it on this device.

@Composable
private fun ThemesDialog(vm: AppViewModel, list: List<app.saverelay.data.Themes.Theme>) {
    // A full page (not a pop-up), so the themes get the whole screen - top screen, bottom
    // screen or single screen. A slim bar on top; the code box and picture tools only open
    // when you ask for them.
    val close = { vm.themes = null }
    var tool by remember { mutableStateOf("") }          // "", "code" or "picture"
    BackHandler { if (tool.isNotEmpty()) tool = "" else close() }
    var code by remember { mutableStateOf("") }
    var bad by remember { mutableStateOf(false) }
    val appear = remember { Animatable(0f) }
    LaunchedEffect(Unit) { appear.animateTo(1f, tween(200)) }
    Box(
        Modifier.fillMaxSize().graphicsLayer { alpha = appear.value }.background(C.Bg)
            .clickable(interactionSource = remember { MutableInteractionSource() }, indication = null) {},
    ) {
        Column(Modifier.fillMaxSize().systemBarsPadding()) {
            // top bar: one row on a wide screen, two on a narrow one (the Thor's bottom screen)
            androidx.compose.foundation.layout.BoxWithConstraints(
                Modifier.fillMaxWidth()
                    .background(Brush.horizontalGradient(listOf(C.Accent.copy(alpha = 0.22f), C.Accent2.copy(alpha = 0.08f), Color.Transparent))),
            ) {
                val narrow = maxWidth < 600.dp
                val chips: @Composable () -> Unit = {
                    ToolChip("Paste code", tool == "code") { tool = if (tool == "code") "" else "code" }
                    ToolChip(if (C.Picture == null) "Picture" else "Picture ✓", tool == "picture") { tool = if (tool == "picture") "" else "picture" }
                }
                Column(Modifier.padding(horizontal = 16.dp, vertical = 10.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                        Column(Modifier.weight(1f)) {
                            Text("Themes", style = T.title, maxLines = 1)
                            Text("Tap one to use it on this device", style = T.small, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        }
                        if (!narrow) chips()
                        Btn("Done", primary = true, onClick = close)
                    }
                    if (narrow) Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) { chips() }
                }
            }
            // the tool you opened, just under the bar
            if (tool == "code") Column(Modifier.fillMaxWidth().background(C.Surface).padding(horizontal = 16.dp, vertical = 10.dp)) {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    Field(code, { code = it; bad = false }, "Paste a theme code (SR1-...)", Modifier.weight(1f), KeyboardType.Ascii)
                    Btn("Use code", primary = true) { bad = !vm.useThemeCode(code); if (!bad) { code = ""; tool = "" } }
                }
                Text(if (bad) "That isn't a SaveRelay theme code. They start with SR1-"
                     else "Make your own on the hub's Themes page, then paste its code here.",
                    style = T.small.copy(color = if (bad) C.Amber else C.Muted), modifier = Modifier.padding(top = 6.dp))
            }
            if (tool == "picture") Box(Modifier.fillMaxWidth().background(C.Surface).padding(horizontal = 16.dp).padding(bottom = 12.dp)) {
                PicturePicker(vm)
            }
            Box(Modifier.fillMaxWidth().height(1.dp).background(C.Border))
            // every theme, as many per row as fit
            val groups = listOf("mine" to "My themes", "code" to "Pasted in", "gallery" to "Community gallery", "builtin" to "Built in")
            androidx.compose.foundation.lazy.grid.LazyVerticalGrid(
                columns = androidx.compose.foundation.lazy.grid.GridCells.Adaptive(168.dp),
                modifier = Modifier.fillMaxWidth().weight(1f),
                contentPadding = androidx.compose.foundation.layout.PaddingValues(16.dp),
                horizontalArrangement = Arrangement.spacedBy(12.dp),
                verticalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                groups.forEach { (src, title) ->
                    val group = list.filter { it.source == src }
                    if (group.isEmpty()) return@forEach
                    item(key = "h-$src", span = { androidx.compose.foundation.lazy.grid.GridItemSpan(maxLineSpan) }) {
                        Text(title.uppercase(), style = T.label, modifier = Modifier.padding(top = 4.dp))
                    }
                    group.forEach { t ->
                        item(key = "$src-${t.name}-${t.author}") {
                            ThemeCard(t, t.name == vm.themeName, Modifier.fillMaxWidth()) { vm.useTheme(t) }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun ToolChip(text: String, on: Boolean, onClick: () -> Unit) {
    Box(
        Modifier.height(40.dp).clip(CircleShape).background(if (on) C.Accent.copy(alpha = 0.22f) else C.Surface2)
            .border(1.dp, if (on) C.Accent else C.Border, CircleShape)
            .focusRing(CircleShape).clickable(onClick = onClick).padding(horizontal = 14.dp),
        contentAlignment = Alignment.Center,
    ) { Text(text, style = T.small.copy(color = C.Text, fontWeight = FontWeight.SemiBold), maxLines = 1) }
}

// Your own background picture, from the gallery: choose or remove it, and how much it's dimmed.
@Composable
private fun PicturePicker(vm: AppViewModel) {
    val pick = rememberLauncherForActivityResult(ActivityResultContracts.PickVisualMedia()) { uri -> if (uri != null) vm.usePicture(uri) }
    Spacer(Modifier.height(12.dp))
    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
        Box(Modifier.width(96.dp).height(54.dp).clip(rc(10)).background(C.Surface2).border(1.dp, C.Border, rc(10)),
            contentAlignment = Alignment.Center) {
            val pic = C.Picture
            if (pic != null) androidx.compose.foundation.Image(pic, null, Modifier.fillMaxSize(),
                contentScale = androidx.compose.ui.layout.ContentScale.Crop)
            else Text("No picture", style = T.small.copy(fontSize = 11.sp))
        }
        Column(Modifier.weight(1f)) {
            Text("Background picture", style = T.body, maxLines = 1)
            if (C.Picture != null) Row(verticalAlignment = Alignment.CenterVertically) {
                Text("Dim", style = T.small)
                androidx.compose.material3.Slider(
                    value = C.PictureDim.toFloat(), onValueChange = { vm.setPictureDim(((it / 5).toInt()) * 5) },
                    valueRange = 0f..85f, modifier = Modifier.weight(1f).padding(horizontal = 8.dp),
                    colors = androidx.compose.material3.SliderDefaults.colors(thumbColor = C.Accent, activeTrackColor = C.Accent,
                        inactiveTrackColor = C.Surface2),
                )
                Text("${C.PictureDim}%", style = T.small, modifier = Modifier.width(40.dp))
            } else Text("A picture from your gallery, behind SaveRelay on this device.", style = T.small, maxLines = 2,
                overflow = TextOverflow.Ellipsis)
        }
        Btn(if (C.Picture == null) "Choose picture" else "Change", primary = C.Picture == null) {
            pick.launch(androidx.activity.result.PickVisualMediaRequest(ActivityResultContracts.PickVisualMedia.ImageOnly))
        }
        if (C.Picture != null) Btn("Remove") { vm.removePicture() }
    }
}

@Composable
private fun ThemeCard(t: app.saverelay.data.Themes.Theme, on: Boolean, modifier: Modifier, onClick: () -> Unit) {
    val c = t.colours.map { Color(0xFF000000 or it.toLong()) }
    val r = when (t.corners) { "sharp" -> 0.35f; "round" -> 1.5f; else -> 1f }
    val shape = RoundedCornerShape((14 * C.R).dp)
    Column(
        modifier.clip(shape).background(C.Surface2)
            .border(if (on) 2.dp else 1.dp, if (on) C.Accent else C.Border, shape)
            .clickable(onClick = onClick).padding(10.dp),
    ) {
        // a tiny SaveRelay in this theme's colours
        Box(Modifier.fillMaxWidth().height(88.dp).clip(RoundedCornerShape((10 * r).dp)).background(c[0])) {
            ThemePattern(t.pattern, c[7], c[8], 0.6f)
            ThemeEffect(t.effect, c[7], c[8], c[4], 0.6f)
            Column(Modifier.padding(8.dp), verticalArrangement = Arrangement.spacedBy(5.dp)) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Box(Modifier.size(10.dp).clip(RoundedCornerShape((3 * r).dp)).background(c[7]))
                    Spacer(Modifier.width(5.dp))
                    Box(Modifier.width(40.dp).height(5.dp).clip(CircleShape).background(c[4]))
                    Spacer(Modifier.weight(1f))
                    Box(Modifier.width(22.dp).height(8.dp).clip(CircleShape).background(c[7]))
                }
                listOf(c[7], c[8], c[2]).forEachIndexed { i, tile ->
                    Row(
                        Modifier.fillMaxWidth().clip(RoundedCornerShape((6 * r).dp)).background(c[1])
                            .border(if (i == 0) 1.5.dp else 1.dp, if (i == 0) c[7] else c[3], RoundedCornerShape((6 * r).dp))
                            .padding(horizontal = 6.dp, vertical = 4.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Box(Modifier.size(10.dp).clip(RoundedCornerShape((3 * r).dp)).background(tile))
                        Spacer(Modifier.width(6.dp))
                        Box(Modifier.weight(1f).height(4.dp).clip(CircleShape).background(c[4].copy(alpha = 0.85f)))
                        Spacer(Modifier.width(6.dp))
                        Box(Modifier.width(14.dp).height(3.dp).clip(CircleShape).background(c[5]))
                    }
                }
            }
        }
        Spacer(Modifier.height(8.dp))
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text(t.name, style = T.body.copy(fontWeight = FontWeight.SemiBold), maxLines = 1, overflow = TextOverflow.Ellipsis,
                modifier = Modifier.weight(1f))
            if (on) Text("IN USE", style = T.label.copy(color = C.Accent2, fontSize = 10.sp))
        }
        Text("by ${t.author}", style = T.small, maxLines = 1, overflow = TextOverflow.Ellipsis)
    }
}

// ---------------------------------------------------------------- what's new
// Versions across the top, the chosen version's changes below, grouped into New / Improved /
// Fixed with coloured tags - the same look as the hub's What's new page.

private fun categoryStyle(name: String): Pair<Color, String> = when (name.lowercase()) {
    "new" -> C.Green to "NEW"
    "improved" -> C.Accent to "IMPROVED"
    "fixed" -> C.Amber to "FIXED"
    "removed" -> C.Red to "REMOVED"
    else -> C.Muted to "CHANGED"
}

@Composable
private fun WhatsNewDialog(versions: List<app.saverelay.data.WhatsNew.Version>, onClose: () -> Unit) {
    BackHandler(onBack = onClose)
    var sel by remember { mutableStateOf(0) }
    val v = versions.getOrNull(sel) ?: return
    Scrim(onClose) {
        Column(
            Modifier.widthIn(max = 760.dp).fillMaxHeight(0.92f).clip(rc(24)).background(C.Surface)
                .border(1.dp, C.Border, rc(24)),
        ) {
            // header band
            Column(
                Modifier.fillMaxWidth()
                    .background(Brush.horizontalGradient(listOf(C.Accent.copy(alpha = 0.28f), C.Green.copy(alpha = 0.12f), Color.Transparent)))
                    .padding(start = 24.dp, end = 16.dp, top = 18.dp, bottom = 16.dp),
            ) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text("What's new", style = T.title, modifier = Modifier.weight(1f))
                    Btn("Close", onClick = onClose)
                }
                Spacer(Modifier.height(12.dp))
                Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    versions.forEachIndexed { i, ver -> FilterChip(if (i == 0) "${ver.version}  -  latest" else ver.version, i == sel) { sel = i } }
                }
            }
            LazyColumn(Modifier.fillMaxWidth().weight(1f), contentPadding = androidx.compose.foundation.layout.PaddingValues(24.dp)) {
                item(key = "head-${v.version}") {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Column(Modifier.weight(1f)) {
                            Text("Version ${v.version}", style = T.title.copy(fontSize = 22.sp))
                            if (v.title.isNotEmpty()) Text(v.title, style = T.muted)
                        }
                        Text("${v.count} change${if (v.count == 1) "" else "s"}", style = T.small.copy(color = C.Text),
                            modifier = Modifier.clip(RoundedCornerShape(50)).background(C.Surface2).padding(horizontal = 12.dp, vertical = 6.dp))
                    }
                }
                v.groups.forEach { g ->
                    val (col, tag) = categoryStyle(g.name)
                    item(key = "g-${v.version}-${g.name}") {
                        Row(Modifier.padding(top = 22.dp, bottom = 4.dp), verticalAlignment = Alignment.CenterVertically) {
                            Row(Modifier.clip(RoundedCornerShape(50)).background(col.copy(alpha = 0.14f)).padding(horizontal = 12.dp, vertical = 5.dp),
                                verticalAlignment = Alignment.CenterVertically) {
                                Box(Modifier.size(7.dp).clip(CircleShape).background(col))
                                Spacer(Modifier.width(8.dp))
                                Text("${g.name.uppercase()}  ${g.changes.size}", style = T.label.copy(color = col))
                            }
                            Spacer(Modifier.width(12.dp))
                            Box(Modifier.weight(1f).height(1.dp).background(Brush.horizontalGradient(listOf(col.copy(alpha = 0.4f), Color.Transparent))))
                        }
                    }
                    items(g.changes) { ch ->
                        Row(Modifier.fillMaxWidth().padding(vertical = 9.dp)) {
                            Text(tag, style = T.label.copy(color = col, fontSize = 10.sp),
                                modifier = Modifier.padding(top = 3.dp).width(84.dp).clip(rc(6))
                                    .background(col.copy(alpha = 0.14f)).padding(vertical = 3.dp),
                                textAlign = androidx.compose.ui.text.style.TextAlign.Center)
                            Spacer(Modifier.width(12.dp))
                            Column(Modifier.weight(1f)) {
                                Text(ch.title, style = T.body.copy(fontWeight = FontWeight.SemiBold))
                                if (ch.detail.isNotEmpty()) {
                                    Row(Modifier.padding(top = 4.dp).height(androidx.compose.foundation.layout.IntrinsicSize.Min)) {
                                        Box(Modifier.width(2.dp).fillMaxHeight().background(col.copy(alpha = 0.45f)))
                                        Spacer(Modifier.width(10.dp))
                                        Text(ch.detail, style = T.muted.copy(lineHeight = 21.sp))
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun SendToDialog(vm: AppViewModel, s: SendTo) {
    Scrim({ vm.sendTo = null }) {
        DialogCard {
            Text("Send to...", style = T.title)
            Spacer(Modifier.height(4.dp))
            Text(s.row.name, style = T.muted, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Spacer(Modifier.height(16.dp))
            s.options.forEachIndexed { i, d ->
                val shape = rc(16)
                val on = i == s.selected
                Row(
                    Modifier.fillMaxWidth().padding(vertical = 4.dp).clip(shape)
                        .background(if (on) C.Surface2 else C.Bg).focusRing(shape, on)
                        .clickable { vm.sendTo = s.copy(selected = i) }.padding(14.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    val color = if (d.kind == "hub") C.Muted else C.Accent
                    Box(Modifier.size(40.dp).clip(CircleShape).background(color.copy(alpha = 0.16f)), contentAlignment = Alignment.Center) {
                        Text(when (d.kind) { "hub" -> "\u25CF"; "pc" -> "\u25A3"; else -> "\u25AF" }, color = color, fontSize = 18.sp)
                    }
                    Spacer(Modifier.width(14.dp))
                    Column(Modifier.weight(1f)) {
                        Text(d.label, style = T.body.copy(fontWeight = FontWeight.SemiBold))
                        Text(when (d.kind) {
                            "hub" -> "Just back it up - nothing else changes"
                            "pc" -> "Goes straight into Cemu on your PC"
                            else -> "Shows up there as \"Sent to you\""
                        }, style = T.small)
                    }
                }
            }
            if (s.options.size == 1) {
                Text("Open SaveRelay on your other devices once and they'll show up here.", style = T.small,
                    modifier = Modifier.padding(top = 6.dp))
            }
            Spacer(Modifier.height(12.dp))
            Field(s.label, { vm.sendTo = s.copy(label = it.take(60)) }, "Name this save (optional) - e.g. Before final boss",
                Modifier.fillMaxWidth(), KeyboardType.Text)
            Text("Named saves are kept forever.", style = T.small, modifier = Modifier.padding(top = 6.dp))
            Spacer(Modifier.height(18.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                Btn(if (s.selected == 0) "Upload" else "Send", Modifier.weight(1f), primary = true) { vm.confirmSendTo() }
                Btn("Cancel", Modifier.weight(1f)) { vm.sendTo = null }
            }
        }
    }
}

@Composable
private fun Toast(vm: AppViewModel) {
    val text = vm.toast ?: return
    LaunchedEffect(text) {
        delay(3000)
        vm.toast = null
    }
    val appear = remember(text) { Animatable(0f) }
    LaunchedEffect(text) { appear.animateTo(1f, tween(220)) }
    Box(Modifier.fillMaxSize().padding(bottom = 28.dp), contentAlignment = Alignment.BottomCenter) {
        Row(
            Modifier.graphicsLayer { alpha = appear.value; translationY = (1f - appear.value) * 30f }
                .clip(RoundedCornerShape(50)).background(C.Surface2).border(1.dp, C.Border, RoundedCornerShape(50))
                .padding(horizontal = 20.dp, vertical = 12.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Box(Modifier.size(9.dp).clip(CircleShape).background(C.Green))
            Spacer(Modifier.width(10.dp))
            Text(text, style = T.body)
        }
    }
}
