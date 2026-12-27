package app.saverelay.ui

import android.graphics.Bitmap
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.animation.animateColorAsState
import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.tween
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.graphics.drawscope.Stroke

/** Highlights whatever has focus, so the app is easy to use with the Thor's D-pad. */
@Composable
fun Modifier.focusRing(shape: RoundedCornerShape = rc(16), selected: Boolean = false): Modifier {
    var focused by remember { mutableStateOf(false) }
    return this
        .onFocusChanged { focused = it.isFocused }
        .border(if (focused || selected) 2.dp else 1.dp, if (focused || selected) C.Accent else C.Border, shape)
}

// The SaveRelay icon: an "S" made of two pixel arrows (blue out, green back).
// Same grid as tools/make_icon.py.
private val LOGO_GRID = listOf(
    "........a....",
    "........aa...",
    ".aaaaaaaaaa..",
    "aaaaaaaaaaa..",
    "aa......aa...",
    "aa......a....",
    "aa...........",
    ".aaaaabbbb...",
    "..aaaabbbbb..",
    "..........bb.",
    "..b.......bb.",
    ".bb.......bb.",
    "bbbbbbbbbbb..",
    "bbbbbbbbbb...",
    ".bb..........",
    "..b.........."
)

@Composable
fun Logo(size: Dp = 40.dp) {
    Box(Modifier.size(size).clip(RoundedCornerShape(size * 0.28f)).background(Color(0xFF12152C))
        .border(1.dp, Color(0x16FFFFFF), RoundedCornerShape(size * 0.28f)), contentAlignment = Alignment.Center) {
        Canvas(Modifier.size(size * 0.78f)) {
            val rows = LOGO_GRID.size
            val cols = LOGO_GRID[0].length
            val cell = minOf(this.size.width / cols, this.size.height / rows)
            val ox = (this.size.width - cols * cell) / 2f
            val oy = (this.size.height - rows * cell) / 2f
            val gap = cell * 0.12f
            for (r in 0 until rows) for (c in 0 until cols) {
                val ch = LOGO_GRID[r][c]
                if (ch == '.') continue
                drawRect(if (ch == 'a') Color(0xFF7FA3FF) else Color(0xFF4FDCAB),
                    topLeft = Offset(ox + c * cell + gap, oy + r * cell + gap),
                    size = androidx.compose.ui.geometry.Size(cell - 2 * gap, cell - 2 * gap))
            }
        }
    }
}

fun initials(name: String): String =
    name.split(Regex("[^A-Za-z0-9']+")).filter { it.isNotEmpty() && it.lowercase() !in setOf("the", "of") }
        .take(2).joinToString("") { it.first().uppercase() }.ifEmpty { "?" }

@Composable
fun GameTile(name: String, id: String, icon: Bitmap?, size: Dp) {
    val shape = RoundedCornerShape(size * 0.25f)
    if (icon != null) {
        Image(icon.asImageBitmap(), null, Modifier.size(size).clip(shape), contentScale = ContentScale.Crop)
    } else {
        var h = 5381L
        id.forEach { h = (h * 33 + it.code) and 0xFFFFFFFFL }
        Box(Modifier.size(size).clip(shape).background(C.Tiles[(h % C.Tiles.size).toInt()]), contentAlignment = Alignment.Center) {
            Text(initials(name), color = C.Text, fontWeight = FontWeight.Bold, fontSize = (size.value * 0.36f).sp)
        }
    }
}

@Composable
fun Chip(text: String, color: Color) {
    Row(
        Modifier.clip(CircleShape).background(color.copy(alpha = 0.16f)).padding(horizontal = 11.dp, vertical = 5.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Box(Modifier.size(7.dp).clip(CircleShape).background(color))
        Spacer(Modifier.width(7.dp))
        Text(text, color = color, fontSize = 13.sp, fontWeight = FontWeight.SemiBold)
    }
}

fun stateLabel(s: SyncState): Pair<String, Color> = when (s) {
    SyncState.IN_SYNC -> "In sync" to C.Green
    SyncState.HUB_NEWER -> "Hub is newer" to C.Accent
    SyncState.LOCAL_NEWER -> "This is newer" to C.Amber
    SyncState.HUB_ONLY -> "Only on hub" to C.Accent
    SyncState.SENT_TO_YOU -> "Sent to you" to C.Accent
    SyncState.LOCAL_ONLY -> "Not on hub" to C.Faint
    SyncState.CONFLICT -> "Both changed" to C.Red
}

@Composable
fun Btn(
    text: String,
    modifier: Modifier = Modifier,
    primary: Boolean = false,
    enabled: Boolean = true,
    onClick: () -> Unit,
) {
    val shape = rc(14)
    val bg = when {
        !enabled -> C.Surface2
        primary -> C.Accent
        else -> C.Surface2
    }
    val fg = when {
        !enabled -> C.Faint
        // light accents (First Snow, Paper's blue is fine) get dark text so the label stays readable
        primary -> if (C.Accent.luminance() > 0.45f) Color(0xFF0B0D12) else Color.White
        else -> C.Text
    }
    Box(
        modifier
            .height(52.dp)
            .clip(shape)
            .background(bg)
            .focusRing(shape)
            .clickable(enabled = enabled, onClick = onClick)
            .padding(horizontal = 18.dp),
        contentAlignment = Alignment.Center,
    ) {
        Text(text, color = fg, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
    }
}

@Composable
fun KV(k: String, v: String) {
    Row(Modifier.fillMaxWidth().padding(vertical = 5.dp), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
        Text(k, style = T.muted, modifier = Modifier.weight(1f))
        Text(v, style = T.body)
    }
}

@Composable
fun SectionLabel(text: String) {
    Text(text.uppercase(), style = T.label, modifier = Modifier.padding(top = 14.dp, bottom = 6.dp))
}

// ---------------------------------------------------------------- game colour + "done" badge

/** The selected game's main colour: from its icon if there is one, else its tile colour. */
fun gameColor(row: GameRow?): Color {
    if (row == null) return C.Accent
    row.icon?.let { icon ->
        try {
            val one = Bitmap.createScaledBitmap(icon.copy(Bitmap.Config.ARGB_8888, false), 1, 1, true)
            return Color(one.getPixel(0, 0))
        } catch (e: Exception) { /* fall through to the tile colour */ }
    }
    var h = 5381L
    row.gameId.forEach { h = (h * 33 + it.code) and 0xFFFFFFFFL }
    return C.Tiles[(h % C.Tiles.size).toInt()]
}

/** A soft wash of the selected game's colour across the top, fading as you switch games. */
@Composable
fun GameGlow(row: GameRow?, strength: Float = 0.30f) {
    if (C.Bg == Color.Black) return     // true black (OLED) themes: no coloured glow
    val target = remember(row?.key, row?.icon) { gameColor(row) }
    val c by animateColorAsState(target, tween(450), label = "glow")
    Box(Modifier.fillMaxSize().background(Brush.verticalGradient(
        0f to c.copy(alpha = strength), 0.55f to c.copy(alpha = 0f), 1f to Color.Transparent)))
}

private fun easeOutBack(t: Float): Float {
    val k = 1.7f
    val u = t - 1f
    return 1f + (k + 1f) * u * u * u + k * u * u
}

/** The "done" moment, same as the Wii U: the badge pops in, a ring draws around it, the
 *  check (or cross) draws itself stroke by stroke, and a soft ripple spreads out once. */
@Composable
fun DoneBadge(ok: Boolean, key: Any, size: Dp = 88.dp) {
    val color = if (ok) C.Green else C.Red
    val p = remember(key) { Animatable(0f) }
    LaunchedEffect(key) { p.animateTo(1f, tween(900, easing = LinearEasing)) }
    Canvas(Modifier.size(size)) {
        val t = p.value * 900f
        fun seg(start: Float, len: Float) = ((t - start) / len).coerceIn(0f, 1f)
        val c = center
        val full = this.size.minDimension / 2f
        val r = full * 0.70f * easeOutBack(seg(0f, 320f)).coerceAtLeast(0.02f)
        val halo = seg(250f, 650f)
        if (halo > 0f && halo < 1f)
            drawCircle(color.copy(alpha = 0.35f * (1f - halo)), radius = r + full * 0.28f * halo, center = c,
                style = Stroke(width = 3.dp.toPx()))
        drawCircle(color.copy(alpha = 0.16f), radius = r, center = c)
        val ringT = seg(60f, 420f)
        val ring = 1f - (1f - ringT) * (1f - ringT) * (1f - ringT)
        if (ring > 0f)
            drawArc(color, -90f, 360f * ring, false, topLeft = Offset(c.x - r, c.y - r), size = Size(r * 2, r * 2),
                style = Stroke(width = 4.dp.toPx(), cap = StrokeCap.Round))
        val d = seg(220f, 300f)
        val s1 = (d / 0.4f).coerceIn(0f, 1f)
        val s2 = ((d - 0.4f) / 0.6f).coerceIn(0f, 1f)
        val w = 5.dp.toPx()
        if (ok) {
            val s = r * 0.42f
            val a = Offset(c.x - s, c.y)
            val b = Offset(c.x - s / 3f, c.y + s * 2f / 3f)
            val e = Offset(c.x + s, c.y - s * 2f / 3f)
            if (s1 > 0f) drawLine(color, a, a + (b - a) * s1, w, StrokeCap.Round)
            if (s2 > 0f) drawLine(color, b, b + (e - b) * s2, w, StrokeCap.Round)
        } else {
            val s = r * 0.34f
            if (s1 > 0f) drawLine(color, Offset(c.x - s, c.y - s), Offset(c.x - s + 2 * s * s1, c.y - s + 2 * s * s1), w, StrokeCap.Round)
            if (s2 > 0f) drawLine(color, Offset(c.x + s, c.y - s), Offset(c.x + s - 2 * s * s2, c.y - s + 2 * s * s2), w, StrokeCap.Round)
        }
    }
}
