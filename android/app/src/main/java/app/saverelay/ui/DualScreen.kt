package app.saverelay.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.foundation.Image
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.blur
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.saverelay.data.PLATFORM_NAMES
import androidx.compose.animation.Crossfade
import androidx.compose.animation.animateColorAsState
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.spring
import androidx.compose.animation.core.tween
import androidx.compose.runtime.getValue
import androidx.compose.ui.draw.scale

/*
 * Dual-screen layout (Ayn Thor and other two-screen devices).
 *   Top screen:    the selected game, big and easy to read, plus controller hints.
 *   Bottom screen: touch list + big Upload / Download buttons + dialogs.
 * The controller works on both: D-pad picks a game, A does the obvious thing.
 */

/** A soft, blurred wash of the selected game's art behind the top screen. */
@Composable
private fun Backdrop(icon: android.graphics.Bitmap?) {
    if (icon == null || android.os.Build.VERSION.SDK_INT < 31) return   // blur needs Android 12+
    if (C.Bg == androidx.compose.ui.graphics.Color.Black) return       // true black (OLED) themes: no glow
    Image(icon.asImageBitmap(), null, Modifier.fillMaxSize().blur(90.dp).alpha(0.45f), contentScale = ContentScale.Crop)
    Box(Modifier.fillMaxSize().background(Brush.verticalGradient(listOf(C.Bg.copy(alpha = 0.35f), C.Bg.copy(alpha = 0.85f), C.Bg))))
}

@Composable
fun TopScreen(vm: AppViewModel) {
    Box(Modifier.fillMaxSize().background(C.Bg)) {
    Backdrop(vm.selected?.icon)
    GameGlow(vm.selected, 0.22f)
    ThemePicture()
    ThemePattern(if (C.Picture != null) "none" else C.Pattern)
    ThemeEffect()
    Column(Modifier.fillMaxSize().padding(horizontal = 32.dp)) {
        Header(vm)
        val row = vm.selected
        if (row == null) {
            Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                Column(horizontalAlignment = Alignment.CenterHorizontally) {
                    Text(if (vm.hasConnectors) "No saves yet" else "Set up an emulator on the bottom screen", style = T.title)
                    Spacer(Modifier.height(8.dp))
                    Text("SaveRelay shows your saves here and the controls on the bottom screen.", style = T.muted)
                }
            }
            return
        }
        // Switching games fades the details across instead of jumping.
        Crossfade(targetState = row.key, modifier = Modifier.fillMaxWidth().weight(1f),
            animationSpec = tween(220), label = "hero") { key ->
        val row = vm.rows.firstOrNull { it.key == key } ?: row
        Row(Modifier.fillMaxSize().padding(bottom = 8.dp)) {
            // hero
            Column(Modifier.weight(0.55f).fillMaxHeight()) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    GameTile(row.name, row.gameId, row.icon, 120.dp)
                    Spacer(Modifier.width(24.dp))
                    Column {
                        Text((PLATFORM_NAMES[row.platform] ?: row.platform).uppercase() + "  -  " + row.gameId,
                            style = T.label)
                        Spacer(Modifier.height(10.dp))
                        val (label, color) = stateLabel(row.state)
                        Chip(label, color)
                    }
                }
                Spacer(Modifier.height(20.dp))
                Text(row.name, style = T.title.copy(fontSize = 34.sp, lineHeight = 40.sp), maxLines = 2, overflow = TextOverflow.Ellipsis)
                Spacer(Modifier.height(12.dp))
                Text(headline(row), style = T.muted.copy(fontSize = 18.sp, lineHeight = 26.sp))
            }
            Spacer(Modifier.width(28.dp))
            // facts
            Column(Modifier.weight(0.45f).fillMaxHeight().clip(rc(20)).background(C.Surface).padding(22.dp)) {
                SectionLabel("On this device")
                if (row.local != null) {
                    KV("Last saved", formatAgo(row.local.lastModified))
                    KV("Emulator", row.connector?.label ?: "-")
                } else Text("Not here yet", style = T.muted)
                if (row.playSeconds >= 60) KV("Played", formatDuration(row.playSeconds))
                SectionLabel("On the hub")
                if (row.hub != null) {
                    KV("Uploaded", formatAgo(row.hub.time))
                    KV(if (row.state == SyncState.SENT_TO_YOU) "Sent by" else "From", "${row.hub.device} (v${row.hub.version})")
                } else Text(if (vm.hubState == HubState.ONLINE) "Not uploaded yet" else "Hub not connected", style = T.muted)
                if (vm.versions.size > 1) {
                    SectionLabel("History")
                    vm.versions.take(4).forEach { v ->
                        Row(Modifier.padding(vertical = 3.dp)) {
                            Text("v${v.id}", style = T.body.copy(fontWeight = FontWeight.SemiBold), modifier = Modifier.width(44.dp))
                            Text(if (v.label.isNotEmpty()) v.label else "${formatAgo(v.time)} from ${v.device}",
                                style = if (v.label.isNotEmpty()) T.body.copy(color = C.Amber) else T.muted, maxLines = 1)
                        }
                    }
                }
            }
        }
        }
        // controller hints
        Row(Modifier.fillMaxWidth().padding(vertical = 14.dp), horizontalArrangement = Arrangement.spacedBy(26.dp),
            verticalAlignment = Alignment.CenterVertically) {
            Hint("↕", "Choose game")
            val main = primaryAction(row)
            Hint("A", main)
            if (main != "Upload") Hint("X", "Upload")        // don't show the same thing twice
            if (main != "Download") Hint("Y", "Download")
            if (vm.canPlay(row)) Hint("+", "Play")
            Spacer(Modifier.weight(1f))
            Text("Touch controls on the bottom screen", style = T.small.copy(color = C.Faint))
        }
    }
    }
}

private fun headline(row: GameRow): String = when (row.state) {
    SyncState.SENT_TO_YOU -> "${row.hub?.device} sent you this save. Press A to put it in ${row.connector?.label}."
    SyncState.HUB_NEWER -> "The hub has a newer save from ${row.hub?.device}. Press A to download it."
    SyncState.HUB_ONLY -> "This save is on the hub but not on this device yet. Press A to get it."
    SyncState.LOCAL_NEWER -> "You've played since the last upload. Press A to send it."
    SyncState.LOCAL_ONLY -> "This save only lives here. Press A to back it up or send it to another device."
    SyncState.IN_SYNC -> "Everything matches the hub. You're good to go."
    SyncState.CONFLICT -> "You played here and ${row.hub?.device} changed it too. Press X to keep this one or Y to take theirs."
}

private fun primaryAction(row: GameRow): String = when (row.state) {
    SyncState.SENT_TO_YOU, SyncState.HUB_NEWER, SyncState.HUB_ONLY -> "Download"
    SyncState.LOCAL_NEWER, SyncState.LOCAL_ONLY -> "Upload"
    SyncState.IN_SYNC -> "In sync"
    SyncState.CONFLICT -> "Choose"
}

@Composable
private fun Hint(btn: String, label: String) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        Box(Modifier.size(30.dp).clip(CircleShape).background(C.Surface2), contentAlignment = Alignment.Center) {
            Text(btn, color = C.Text, fontSize = 14.sp, fontWeight = FontWeight.Bold)
        }
        Spacer(Modifier.width(9.dp))
        Text(label, style = T.muted.copy(fontSize = 16.sp))
    }
}

@Composable
fun BottomScreen(vm: AppViewModel) {
    Box(Modifier.fillMaxSize().background(C.Bg)) {
        GameGlow(vm.selected, 0.18f)
        ThemePicture()
        ThemePattern(if (C.Picture != null) "none" else C.Pattern)
        ThemeEffect()
        Column(Modifier.fillMaxSize().padding(16.dp)) {
            if (vm.showSettings) {
                Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.padding(bottom = 10.dp)) {
                    Text("Settings", style = T.h2, modifier = Modifier.weight(1f))
                    Btn("Done") { vm.showSettings = false }
                }
                SettingsScreen(vm)
            } else if (!vm.hasConnectors) {
                Column(Modifier.fillMaxSize(), verticalArrangement = Arrangement.Center, horizontalAlignment = Alignment.CenterHorizontally) {
                    Text("Let's find your saves", style = T.title)
                    Spacer(Modifier.height(14.dp))
                    Btn("Open settings", primary = true) { vm.showSettings = true }
                }
            } else {
                UpdateBanner(vm)
                val rows = vm.visibleRows()
                val groups = vm.groups()
                val state = rememberLazyListState()
                // where the selected game is in the list, counting the console headings above it
                val selIndex = if (groups == null) rows.indexOfFirst { it.key == vm.selected?.key } else {
                    var i = 0; var found = -1
                    for (g in groups) { i++; val k = g.rows.indexOfFirst { it.key == vm.selected?.key }
                        if (k >= 0) { found = i + k; break }; i += g.rows.size }
                    found
                }
                LaunchedEffect(selIndex) { if (selIndex >= 0) state.animateScrollToItem(maxOf(0, selIndex - 1)) }
                LazyColumn(Modifier.weight(1f), state = state, verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    if (groups == null) items(rows, key = { it.key }) { row -> BottomRow(vm, row) }
                    else groups.forEach { g ->
                        item(key = "group-${g.platform}") { GroupHeader(vm, g, compact = true) }
                        items(g.rows, key = { it.key }) { row -> BottomRow(vm, row) }
                    }
                }
                Spacer(Modifier.height(12.dp))
                val row = vm.selected
                val hubOk = vm.hubState == HubState.ONLINE
                Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    Btn("Upload", Modifier.weight(1f), primary = row?.state == SyncState.LOCAL_NEWER || row?.state == SyncState.LOCAL_ONLY,
                        enabled = hubOk && row?.local != null) { row?.let { vm.askUpload(it) } }
                    Btn("Download", Modifier.weight(1f),
                        primary = row?.state in setOf(SyncState.HUB_NEWER, SyncState.HUB_ONLY, SyncState.SENT_TO_YOU),
                        enabled = hubOk && row?.hub != null) { row?.let { vm.askDownload(it) } }
                    if (row != null && vm.canPlay(row)) Btn("Play", Modifier.weight(1f), primary = true) { vm.play(row) }
                    Btn("⚙") { vm.showSettings = true }
                }
            }
        }
        Overlays(vm)
    }
}

@Suppress("unused")
private val unusedColor = Color.Unspecified

@Composable
private fun BottomRow(vm: AppViewModel, row: GameRow) {
    val on = row.key == vm.selected?.key
    val shape = rc(14)
    val bg by animateColorAsState(if (on) C.Surface2 else C.Surface.copy(alpha = 0.92f), tween(180), label = "row")
    val tint by animateFloatAsState(if (on) 0.16f else 0f, tween(220), label = "tint")
    val grow by animateFloatAsState(if (on) 1.1f else 1f, spring(dampingRatio = 0.55f, stiffness = 500f), label = "grow")
    Row(
        Modifier.fillMaxWidth().clip(shape).background(bg)
            .background(Brush.horizontalGradient(listOf(C.Accent.copy(alpha = tint), Color.Transparent)))
            .focusRing(shape, on).clickable { vm.select(row) }.padding(10.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Box(Modifier.scale(grow)) { GameTile(row.name, row.gameId, row.icon, 38.dp) }
        Spacer(Modifier.width(12.dp))
        Text(row.name, style = T.body.copy(fontWeight = FontWeight.SemiBold), maxLines = 1,
            overflow = TextOverflow.Ellipsis, modifier = Modifier.weight(1f))
        val (label, color) = stateLabel(row.state)
        Box(Modifier.size(10.dp).clip(CircleShape).background(color))
        Spacer(Modifier.width(6.dp))
        Text(label, color = color, fontSize = 12.sp, fontWeight = FontWeight.SemiBold)
    }
}
