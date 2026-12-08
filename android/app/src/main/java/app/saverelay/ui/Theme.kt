package app.saverelay.ui

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.sp

// Same palette as the Wii U app and the hub web page.
object C {
    val Bg = Color(0xFF07080A)
    val Surface = Color(0xFF101216)
    val Surface2 = Color(0xFF181B21)
    val Border = Color(0xFF22262E)
    val Text = Color(0xFFF2F4F8)
    val Muted = Color(0xFF8A919E)
    val Faint = Color(0xFF525865)
    val Accent = Color(0xFF5B8CFF)
    val Green = Color(0xFF34D399)
    val Amber = Color(0xFFFBBF24)
    val Red = Color(0xFFF87171)
    val Tiles = listOf(0xFF34456B, 0xFF4A3A6B, 0xFF2C5A4E, 0xFF6A4A36, 0xFF325A6B, 0xFF5C3A55, 0xFF4F5A2F).map { Color(it) }
}

object T {
    val title = TextStyle(fontSize = 26.sp, fontWeight = FontWeight.Bold, color = C.Text)
    val h2 = TextStyle(fontSize = 19.sp, fontWeight = FontWeight.SemiBold, color = C.Text)
    val body = TextStyle(fontSize = 16.sp, fontWeight = FontWeight.Medium, color = C.Text)
    val muted = TextStyle(fontSize = 15.sp, fontWeight = FontWeight.Medium, color = C.Muted)
    val small = TextStyle(fontSize = 13.sp, fontWeight = FontWeight.Medium, color = C.Muted)
    val label = TextStyle(fontSize = 12.sp, fontWeight = FontWeight.SemiBold, color = C.Faint, letterSpacing = 1.sp)
}

@Composable
fun SaveRelayTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = darkColorScheme(
            primary = C.Accent, onPrimary = Color.White, background = C.Bg, surface = C.Surface,
            onSurface = C.Text, onBackground = C.Text, surfaceVariant = C.Surface2, outline = C.Border,
        ),
        content = content,
    )
}
