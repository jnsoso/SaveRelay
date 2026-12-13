package app.saverelay.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.saverelay.data.Themes

// The colours everything is drawn with. They start as SaveRelay's own (same as the Wii U and
// the hub page) and change when you pick a theme; every screen redraws by itself.
object C {
    var Bg by mutableStateOf(Color(0xFF07080A))
    var Surface by mutableStateOf(Color(0xFF101216))
    var Surface2 by mutableStateOf(Color(0xFF181B21))
    var Border by mutableStateOf(Color(0xFF22262E))
    var Text by mutableStateOf(Color(0xFFF2F4F8))
    var Muted by mutableStateOf(Color(0xFF8A919E))
    var Faint by mutableStateOf(Color(0xFF525865))
    var Accent by mutableStateOf(Color(0xFF5B8CFF))
    var Accent2 by mutableStateOf(Color(0xFF34D399))
    val Green = Color(0xFF34D399)
    val Amber = Color(0xFFFBBF24)
    val Red = Color(0xFFF87171)
    val Tiles = listOf(0xFF34456B, 0xFF4A3A6B, 0xFF2C5A4E, 0xFF6A4A36, 0xFF325A6B, 0xFF5C3A55, 0xFF4F5A2F).map { Color(it) }

    /** Corner roundness: 0.35 sharp, 1 normal, 1.5 round. */
    var R by mutableStateOf(1f)
    var Pattern by mutableStateOf("none")

    fun apply(t: Themes.Theme) {
        val c = t.colours.map { Color(0xFF000000 or it.toLong()) }
        Bg = c[0]; Surface = c[1]; Surface2 = c[2]; Border = c[3]; Text = c[4]; Muted = c[5]; Faint = c[6]
        Accent = c[7]; Accent2 = c[8]
        R = when (t.corners) { "sharp" -> 0.35f; "round" -> 1.5f; else -> 1f }
        Pattern = t.pattern
    }
}

/** Rounded corners that follow the theme's corner style. */
fun rc(dp: Int) = RoundedCornerShape((dp * C.R).dp)

object T {
    val title get() = TextStyle(fontSize = 26.sp, fontWeight = FontWeight.Bold, color = C.Text)
    val h2 get() = TextStyle(fontSize = 19.sp, fontWeight = FontWeight.SemiBold, color = C.Text)
    val body get() = TextStyle(fontSize = 16.sp, fontWeight = FontWeight.Medium, color = C.Text)
    val muted get() = TextStyle(fontSize = 15.sp, fontWeight = FontWeight.Medium, color = C.Muted)
    val small get() = TextStyle(fontSize = 13.sp, fontWeight = FontWeight.Medium, color = C.Muted)
    val label get() = TextStyle(fontSize = 12.sp, fontWeight = FontWeight.SemiBold, color = C.Faint, letterSpacing = 1.sp)
}

/** The theme's background pattern (dots, grid, scanlines, stars...), drawn faintly over the background. */
@Composable
fun ThemePattern(pattern: String = C.Pattern, accent: Color = C.Accent, accent2: Color = C.Accent2, scale: Float = 1f) {
    if (pattern == "none") return
    Canvas(Modifier.fillMaxSize()) {
        val c = accent.copy(alpha = if (pattern == "stars") 0.22f else 0.11f)
        val w = size.width
        val h = size.height
        val d = density * scale
        when (pattern) {
            "dots" -> { var y = 11 * d; while (y < h) { var x = 11 * d; while (x < w) { drawCircle(c, 1.4f * d, Offset(x, y)); x += 22 * d }; y += 22 * d } }
            "grid" -> {
                var x = 0f; while (x < w) { drawLine(c, Offset(x, 0f), Offset(x, h), d); x += 34 * d }
                var y = 0f; while (y < h) { drawLine(c, Offset(0f, y), Offset(w, y), d); y += 34 * d }
            }
            "scanlines" -> { var y = 0f; while (y < h) { drawLine(c, Offset(0f, y), Offset(w, y), d); y += 4 * d } }
            "diagonal" -> { var x = -h; while (x < w) { drawLine(c, Offset(x, h), Offset(x + h, 0f), 2 * d); x += 16 * d } }
            "stars" -> {
                // the same sky every time: a tiny fixed random sequence
                var seed = 12345L
                fun rnd(): Float { seed = (seed * 1103515245 + 12345) and 0x7fffffffL; return (seed % 10000) / 10000f }
                repeat(((w * h) / (60 * d * 60 * d)).toInt().coerceIn(20, 600)) { i ->
                    val col = if (i % 5 == 0) accent2.copy(alpha = 0.25f) else c
                    drawCircle(col, (if (i % 7 == 0) 1.6f else 1f) * d, Offset(rnd() * w, rnd() * h))
                }
            }
        }
    }
}

@Composable
fun SaveRelayTheme(content: @Composable () -> Unit) {
    val light = C.Bg.luminance() > 0.5f
    MaterialTheme(
        colorScheme = if (light) lightColorScheme(
            primary = C.Accent, onPrimary = Color.White, background = C.Bg, surface = C.Surface,
            onSurface = C.Text, onBackground = C.Text, surfaceVariant = C.Surface2, outline = C.Border,
        ) else darkColorScheme(
            primary = C.Accent, onPrimary = Color.White, background = C.Bg, surface = C.Surface,
            onSurface = C.Text, onBackground = C.Text, surfaceVariant = C.Surface2, outline = C.Border,
        ),
        content = content,
    )
}
