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

/** Highlights whatever has focus, so the app is easy to use with the Thor's D-pad. */
@Composable
fun Modifier.focusRing(shape: RoundedCornerShape = RoundedCornerShape(16.dp), selected: Boolean = false): Modifier {
    var focused by remember { mutableStateOf(false) }
    return this
        .onFocusChanged { focused = it.isFocused }
        .border(if (focused || selected) 2.dp else 1.dp, if (focused || selected) C.Accent else C.Border, shape)
}

@Composable
fun Logo(size: Dp = 40.dp) {
    Box(Modifier.size(size).clip(RoundedCornerShape(size * 0.3f)).background(C.Accent), contentAlignment = Alignment.Center) {
        Canvas(Modifier.size(size * 0.55f)) {
            val w = this.size.width
            val s = w / 22f
            val stroke = 2.6f * s
            fun l(x0: Float, y0: Float, x1: Float, y1: Float) =
                drawLine(Color.White, Offset(x0 * s, y0 * s), Offset(x1 * s, y1 * s), stroke, StrokeCap.Round)
            l(2f, 7f, 20f, 7f); l(20f, 7f, 15f, 2f)
            l(20f, 15f, 2f, 15f); l(2f, 15f, 7f, 20f)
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
    val shape = RoundedCornerShape(14.dp)
    val bg = when {
        !enabled -> C.Surface2
        primary -> C.Accent
        else -> C.Surface2
    }
    val fg = when {
        !enabled -> C.Faint
        primary -> Color.White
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
