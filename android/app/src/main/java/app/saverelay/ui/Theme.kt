package app.saverelay.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.BlendMode
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.withTransform
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.saverelay.data.Themes
import kotlin.math.floor
import kotlin.math.roundToInt
import kotlin.math.sin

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
    var Effect by mutableStateOf("none")
    /** Your own background picture on this device (null = none), and how much it's dimmed (0..85). */
    var Picture by mutableStateOf<ImageBitmap?>(null)
    var PictureDim by mutableStateOf(40)

    fun apply(t: Themes.Theme) {
        val c = t.colours.map { Color(0xFF000000 or it.toLong()) }
        Bg = c[0]; Surface = c[1]; Surface2 = c[2]; Border = c[3]; Text = c[4]; Muted = c[5]; Faint = c[6]
        Accent = c[7]; Accent2 = c[8]
        R = when (t.corners) { "sharp" -> 0.35f; "round" -> 1.5f; else -> 1f }
        Pattern = t.pattern
        Effect = t.effect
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

/**
 * Your background picture, filling the screen and tinted in the theme's background colour so the
 * text stays easy to read (the same as on the PC and Wii U). Draws nothing without one.
 */
@Composable
fun ThemePicture() {
    val pic = C.Picture ?: return
    Image(pic, null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop)
    Box(Modifier.fillMaxSize().background(C.Bg.copy(alpha = C.PictureDim / 100f)))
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

/**
 * The theme's animated background (stars, snow, bubbles, fireflies, rain, aurora), the same
 * effects with the same speeds as the hub page (srFx) and the Wii U.
 */
@Composable
fun ThemeEffect(effect: String = C.Effect, accent: Color = C.Accent, accent2: Color = C.Accent2, text: Color = C.Text,
                scale: Float = 1f) {
    if (effect == "none") return
    var t by remember { mutableStateOf(0f) }
    val paint = remember {
        android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG).apply {
            typeface = android.graphics.Typeface.create(android.graphics.Typeface.MONOSPACE, android.graphics.Typeface.BOLD)
            textAlign = android.graphics.Paint.Align.CENTER
        }
    }
    LaunchedEffect(effect) {
        val start = withFrameNanos { it }
        while (true) withFrameNanos { now -> t = (now - start) / 1e9f }
    }
    Canvas(Modifier.fillMaxSize()) {
        val d = density * scale
        val w = size.width
        val h = size.height
        if (w < 1f || h < 1f) return@Canvas
        val area = w * h / (d * d)
        fun n(k: Float) = (area / k).roundToInt().coerceAtLeast(6)
        fun rnd(i: Int): Float { val x = sin(i * 127.1 + 311.7) * 43758.5453; return (x - floor(x)).toFloat() }
        fun wrap(v: Float, m: Float) = ((v % m) + m) % m
        fun a(c: Color, alpha: Float) = c.copy(alpha = alpha.coerceIn(0f, 1f))
        fun dot(x: Float, y: Float, r: Float, c: Color, al: Float) = drawCircle(
            Brush.radialGradient(0f to a(c, al), .35f to a(c, al * .45f), 1f to Color.Transparent, center = Offset(x, y), radius = r),
            r, Offset(x, y))
        // shapes for the holidays, all drawn the same way round so overlapping parts fill as one
        fun poly(p: androidx.compose.ui.graphics.Path, vararg xy: Float) {
            p.moveTo(xy[0], xy[1])
            var k = 2
            while (k < xy.size) { p.lineTo(xy[k], xy[k + 1]); k += 2 }
            p.close()
        }
        fun ell(p: androidx.compose.ui.graphics.Path, cx: Float, cy: Float, rx: Float, ry: Float) {
            p.moveTo(cx + rx, cy)
            for (k in 1..23) { val an = k * 6.2831853f / 24; p.lineTo(cx + rx * kotlin.math.cos(an), cy + ry * sin(an)) }
            p.close()
        }
        fun lights() {
            // a string of twinkling Christmas lights along the top
            val per = 220 * d
            val sag = 26 * d
            val y0 = 14 * d
            val cols = listOf(accent, accent2, Color(0xFF4DABFF), Color(0xFF3DDC84))
            var j = 0
            while (j * per < w) {
                for (s in 0 until 16) {
                    val u0 = s / 16f
                    val u1 = (s + 1) / 16f
                    drawLine(a(text, .22f), Offset(j * per + u0 * per, y0 + sag * sin(3.1415927f * u0)),
                        Offset(j * per + u1 * per, y0 + sag * sin(3.1415927f * u1)), 1.5f * d)
                }
                j++
            }
            for (k in 0 until kotlin.math.ceil(w / (40 * d)).toInt()) {
                val x = k * 40 * d + 20 * d
                val y = y0 + sag * sin(3.1415927f * ((x % per) / per)) + 7 * d
                val tw = .55f + .45f * sin(t * 2.2f + k * 1.9f) * sin(t * .7f + k * .3f)
                val c = cols[k % 4]
                dot(x, y, 16 * d, c, .5f * tw)
                drawOval(a(c, .65f + .35f * tw), Offset(x - 4 * d, y - 5.6f * d), Size(8 * d, 11.2f * d))
                drawRect(a(text, .35f), Offset(x - 1.5f * d, y - 7.5f * d), Size(3 * d, 3 * d))
            }
        }
        when (effect) {
            "stars" -> {
                for (i in 0 until n(3200f)) {
                    val z = .25f + rnd(i) * .75f
                    val x = wrap(rnd(i + 1) * w - t * 10 * z * d, w)
                    val y = rnd(i + 2) * h
                    val tw = .55f + .45f * sin(t * (1.5f + 2 * rnd(i + 3)) + i)
                    val c = if (i % 6 != 0) text else accent2
                    val s = (.7f + 1.1f * z) * d
                    drawRect(a(c, (.2f + .6f * z) * tw), Offset(x - s / 2, y - s / 2), Size(s, s))
                    if (rnd(i + 4) > .93f) dot(x, y, 6 * z * d, c, .35f * tw)
                }
                // now and then, a shooting star
                val k = floor(t / 6).toInt()
                val p = t / 6 - k
                if (rnd(k * 7 + 1) > .35f && p < .14f) {
                    val q = p / .14f
                    val x = rnd(k * 7 + 2) * w * .7f + w * .15f + q * 240 * d
                    val y = rnd(k * 7 + 3) * h * .35f + q * 110 * d
                    val len = 170 * d
                    drawLine(Brush.linearGradient(listOf(a(text, .9f * (1 - q)), Color.Transparent), Offset(x, y), Offset(x - len, y - len * .46f)),
                        Offset(x, y), Offset(x - len, y - len * .46f), 1.6f * d)
                }
            }
            "snow", "festive" -> {
            if (effect == "festive") lights()
            for (i in 0 until n(4200f)) {
                val z = .25f + rnd(i) * .75f
                val y = wrap(rnd(i + 2) * (h + 30) + t * (14 + 34 * z) * d, h + 30) - 15
                val x = wrap(rnd(i + 1) * w + sin(t * (.4f + .6f * rnd(i + 3)) + i) * 22 * d * z + t * 6 * d, w)
                val r = (.8f + 2.6f * z) * d
                if (z > .8f) dot(x, y, r * 2.4f, text, .55f * z) else drawCircle(a(text, .2f + .55f * z), r, Offset(x, y))
            }
            }
            "bubbles" -> for (i in 0 until n(15000f)) {
                val z = .3f + rnd(i) * .7f
                val r = (5 + 22 * z) * d
                val y = h + r - wrap(rnd(i + 2) * (h + 2 * r) + t * (12 + 26 * z) * d, h + 2 * r)
                val x = rnd(i + 1) * w + sin(t * (.6f + .5f * rnd(i + 3)) + i * 1.7f) * 16 * d
                val c = if (i % 3 != 0) accent else accent2
                drawCircle(Brush.radialGradient(0f to a(c, .02f), .85f to a(c, .10f * z), 1f to a(c, .42f * z),
                    center = Offset(x, y), radius = r), r, Offset(x, y))
                drawArc(a(text, .35f * z), 200f, 46f, false, Offset(x - r * .68f, y - r * .68f), Size(r * 1.36f, r * 1.36f),
                    style = Stroke(1.4f * d))
            }
            "fireflies" -> for (i in 0 until n(13000f)) {
                val x = (rnd(i + 1) + .07f * sin(t * .21f + i) + .04f * sin(t * .53f + i * 2)) * w
                val y = (rnd(i + 2) + .07f * kotlin.math.cos(t * .17f + i * 3) + .04f * sin(t * .41f + i)) * h
                val s0 = .5f + .5f * sin(t * (.9f + rnd(i + 3)) + i * 2)
                val al = s0 * s0
                dot(x, y, 16 * d, accent2, .55f * al)
                drawRect(a(Color.White, .7f * al), Offset(x - d, y - d), Size(2 * d, 2 * d))
            }
            "rain" -> for (i in 0 until n(3800f)) {
                val z = .35f + rnd(i) * .65f
                val len = (16 + 26 * z) * d
                val y = wrap(rnd(i + 2) * (h + len) + t * (380 + 420 * z) * d, h + len) - len
                val x = wrap(rnd(i + 1) * w - y * .16f, w)
                val end = Offset(x - len * .16f, y + len)
                drawLine(Brush.linearGradient(listOf(Color.Transparent, a(accent, .1f + .4f * z)), Offset(x, y), end),
                    Offset(x, y), end, 1.2f * d)
            }
            "code" -> {
                // falling columns of glowing characters, the bright one at the front of each trail
                val cw = 16 * d
                val ch = 17 * d
                val glyphs = "0123456789ABCDEF<>=+*:;#$%&"
                paint.textSize = 14 * d
                val nc = kotlin.math.ceil(w / cw).toInt()
                val canvas = drawContext.canvas.nativeCanvas
                for (i in 0 until nc) {
                    if (rnd(i + 3) < .3f) continue
                    val sp = (55 + 120 * rnd(i)) * d
                    val len = 8 + (16 * rnd(i + 1)).toInt()
                    val period = h + len * ch
                    val hy = wrap(rnd(i + 2) * period + t * sp, period)
                    val x = i * cw + cw / 2
                    val st = (t * (3 + 5 * rnd(i + 4))).toInt()
                    for (k in 0 until len) {
                        val y = hy - k * ch
                        if (y < -ch || y > h + ch) continue
                        val q = ((i * 73 + k * 31 + 1) * -1640531535) xor ((st + k * 7) * 40503)
                        paint.color = if (k == 0) a(text, .95f).toArgb()
                            else a(accent, .75f * Math.pow((1.0 - k.toDouble() / len), 1.4).toFloat()).toArgb()
                        canvas.drawText(glyphs[((q ushr 3) % glyphs.length)].toString(), x, y + paint.textSize * .35f, paint)
                    }
                }
            }
            "clovers" -> for (i in 0 until n(11000f)) {
                val z = .3f + rnd(i) * .7f
                val s = (9 + 11 * z) * d
                val y = wrap(rnd(i + 2) * (h + 60 * d) + t * (16 + 26 * z) * d, h + 60 * d) - 30 * d
                val x = wrap(rnd(i + 1) * w + sin(t * (.4f + .5f * rnd(i + 3)) + i) * 30 * d * z + t * 6 * d, w)
                val al = .3f + .5f * z
                if (i % 6 == 0) {   // a lucky gold coin, glinting now and then
                    val tw = .5f + .5f * sin(t * 3 + i)
                    dot(x, y, s * 1.6f, accent2, .3f * tw)
                    drawCircle(a(accent2, al + .15f), s * .5f, Offset(x, y))
                    drawCircle(a(text, .35f * al), s * .34f, Offset(x, y), style = Stroke(1.2f * d))
                    if (tw > .85f) {
                        drawRect(a(Color.White, (tw - .85f) * 5), Offset(x - s * .5f, y - s * .62f - .6f * d), Size(s * .45f, 1.2f * d))
                        drawRect(a(Color.White, (tw - .85f) * 5), Offset(x - s * .28f - .6f * d, y - s * .85f), Size(1.2f * d, s * .45f))
                    }
                    continue
                }
                val rt = t * (.5f + .8f * rnd(i + 4)) * (if (i % 2 != 0) 1 else -1) + i
                val p = androidx.compose.ui.graphics.Path()
                for (k in 0 until 4) {
                    val c = kotlin.math.cos(k * 1.5707964f)
                    val sn = sin(k * 1.5707964f)
                    ell(p, .52f * c - .21f * sn, .52f * sn + .21f * c, .25f, .25f)
                    ell(p, .52f * c + .21f * sn, .52f * sn - .21f * c, .25f, .25f)
                    poly(p, 0f, 0f, .5f * c + .46f * sn, .5f * sn - .46f * c, .5f * c - .46f * sn, .5f * sn + .46f * c)
                }
                poly(p, -.04f, 0f, .04f, 0f, .3f, .95f, .22f, .97f)
                withTransform({ translate(x, y); rotate(rt * 57.29578f, Offset.Zero); scale(s, s, Offset.Zero) }) { drawPath(p, a(accent, al)) }
            }
            "spooky" -> {
                // a pale moon, jack-o'-lanterns floating up, and bats flapping across
                dot(w * .84f, h * .2f, 170 * d, text, .14f)
                drawCircle(a(text, .28f), 50 * d, Offset(w * .84f, h * .2f))
                for (i in 0 until kotlin.math.max(3, (area / 150000f).roundToInt())) {
                    val z = .4f + rnd(i + 50) * .6f
                    val r = (16 + 14 * z) * d
                    val y = h + 2 * r - wrap(rnd(i + 52) * (h + 4 * r) + t * (8 + 8 * z) * d, h + 4 * r)
                    val x = rnd(i + 51) * w + sin(t * .5f + i * 2.1f) * 20 * d
                    val fk = .75f + .25f * sin(t * 9 + i * 3) * sin(t * 5.3f + i)
                    dot(x, y, r * 3, accent, .22f * fk)
                    val body = androidx.compose.ui.graphics.Path()
                    ell(body, -.42f, 0f, .52f, .8f); ell(body, .42f, 0f, .52f, .8f); ell(body, 0f, 0f, .56f, .85f)
                    val face = androidx.compose.ui.graphics.Path()
                    poly(face, -.45f, -.12f, -.3f, -.4f, -.15f, -.12f)
                    poly(face, .15f, -.12f, .3f, -.4f, .45f, -.12f)
                    poly(face, -.08f, .06f, 0f, -.08f, .08f, .06f)
                    poly(face, -.55f, .2f, .55f, .2f, .4f, .5f, .2f, .38f, 0f, .55f, -.2f, .38f, -.4f, .5f)
                    withTransform({ translate(x, y); scale(r, r, Offset.Zero) }) {
                        drawPath(body, a(accent, .75f + .2f * z))
                        drawRect(Color(0xE64C8C3C), Offset(-.08f, -1.02f), Size(.16f, .3f))
                        drawPath(face, a(Color(0xFFFFD54A), .85f * fk))
                    }
                }
                for (i in 0 until kotlin.math.max(4, (area / 60000f).roundToInt())) {
                    val z = .35f + rnd(i + 60) * .65f
                    val bw = (18 + 22 * z) * d
                    val dir = if (i % 2 != 0) 1f else -1f
                    val x = wrap(rnd(i + 61) * (w + 200 * d) + dir * t * (40 + 50 * z) * d, w + 200 * d) - 100 * d
                    val y = (.08f + .5f * rnd(i + 62)) * h + sin(t * (.7f + .5f * rnd(i + 63)) + i) * 25 * d
                    val f = sin(t * (7 + 4 * rnd(i + 64)) + i)
                    // a black bat with pointed ears and scalloped wings, and a faint rim of light
                    val wing = floatArrayOf(.08f, -.12f, .3f, -.3f, .6f, -.4f, 1f, -.22f, .82f, -.02f, .74f, .14f, .58f, 0f,
                        .48f, .2f, .32f, .04f, .2f, .18f, .08f, .1f)
                    for (k in wing.indices step 2) wing[k + 1] += f * .55f * wing[k]
                    val nw = wing.size / 2
                    val left = FloatArray(wing.size)
                    for (k in 0 until nw) { left[2 * k] = -wing[2 * (nw - 1 - k)]; left[2 * k + 1] = wing[2 * (nw - 1 - k) + 1] }
                    val bat = androidx.compose.ui.graphics.Path()
                    poly(bat, *wing); poly(bat, *left)
                    ell(bat, 0f, .04f, .13f, .24f); ell(bat, 0f, -.2f, .1f, .1f)
                    poly(bat, -.11f, -.24f, -.08f, -.42f, -.03f, -.26f); poly(bat, .03f, -.26f, .08f, -.42f, .11f, -.24f)
                    withTransform({ translate(x, y); scale(bw, bw, Offset.Zero) }) {
                        drawPath(bat, a(text, .22f), style = Stroke(.06f, join = androidx.compose.ui.graphics.StrokeJoin.Round))
                        drawPath(bat, Color(0xF008060A))
                    }
                }
            }
            "harvest" -> {
                // maple leaves and acorns tumbling down, and a turkey in the corner
                val half = floatArrayOf(0f, -1f, .15f, -.6f, .4f, -.75f, .33f, -.35f, .8f, -.45f, .58f, -.1f, .95f, .15f,
                    .48f, .2f, .55f, .5f, .12f, .32f, .05f, .35f, .05f, .95f)
                val nh = half.size / 2
                val leafPts = FloatArray(half.size * 2 - 2)
                for (k in 0 until nh) { leafPts[2 * k] = half[2 * k]; leafPts[2 * k + 1] = half[2 * k + 1] }
                for (k in 1 until nh) { val src = nh - k; leafPts[2 * (nh + k - 1)] = -half[2 * src]; leafPts[2 * (nh + k - 1) + 1] = half[2 * src + 1] }
                val maple = androidx.compose.ui.graphics.Path().also { poly(it, *leafPts) }
                val nut = androidx.compose.ui.graphics.Path().also { ell(it, 0f, .15f, .42f, .55f) }
                val cap = androidx.compose.ui.graphics.Path().also {
                    ell(it, 0f, -.25f, .52f, .32f); poly(it, -.06f, -.62f, .06f, -.62f, .06f, -.42f, -.06f, -.42f)
                }
                for (i in 0 until n(9000f)) {
                    val z = .3f + rnd(i) * .7f
                    val s = (8 + 10 * z) * d
                    val y = wrap(rnd(i + 2) * (h + 60 * d) + t * (18 + 28 * z) * d, h + 60 * d) - 30 * d
                    val x = wrap(rnd(i + 1) * w + sin(t * (.5f + .6f * rnd(i + 3)) + i) * 40 * d * z + t * 8 * d, w)
                    val al = .35f + .5f * z
                    val rt = t * (.7f + 1.1f * rnd(i + 4)) * (if (i % 2 != 0) 1 else -1) + i
                    withTransform({ translate(x, y); rotate(rt * 57.29578f, Offset.Zero); scale(s, s, Offset.Zero) }) {
                        if (i % 4 == 3) {
                            drawPath(nut, a(Color(0xFFC8894A), al + .1f))
                            drawPath(cap, a(Color(0xFF6B4226), al + .15f))
                        } else drawPath(maple, a(if (i % 3 != 0) accent else accent2, al))
                    }
                }
                val r = 46 * d
                val sp = 1 + .06f * sin(t * 2.2f)
                withTransform({ translate(90 * d, h - 100 * d + sin(t * 1.6f) * 3 * d); scale(r, r, Offset.Zero) }) {
                    for (k in 0 until 7) {
                        val an = -1.5707964f + (k - 3) * .38f * sp
                        val cx = kotlin.math.cos(an) * .9f
                        val cy = -.1f + sin(an) * .9f
                        val ca = kotlin.math.cos(an + 1.5707964f)
                        val sa = sin(an + 1.5707964f)
                        val fp = androidx.compose.ui.graphics.Path()
                        fp.moveTo(cx + .26f * ca, cy + .26f * sa)
                        for (q in 1..23) {
                            val u = q * 6.2831853f / 24
                            val ex = .26f * kotlin.math.cos(u)
                            val ey = .6f * sin(u)
                            fp.lineTo(cx + ex * ca - ey * sa, cy + ex * sa + ey * ca)
                        }
                        fp.close()
                        drawPath(fp, a(if (k % 2 != 0) accent2 else accent, .95f))
                    }
                    drawPath(androidx.compose.ui.graphics.Path().also { ell(it, 0f, .15f, .55f, .6f) }, Color(0xFF7A4A2A))
                    drawPath(androidx.compose.ui.graphics.Path().also { ell(it, 0f, -.45f, .25f, .25f) }, Color(0xFF9A6238))
                    drawPath(androidx.compose.ui.graphics.Path().also { ell(it, -.09f, -.5f, .05f, .05f); ell(it, .09f, -.5f, .05f, .05f) }, Color(0xFF1A1A1A))
                    drawPath(androidx.compose.ui.graphics.Path().also { poly(it, -.07f, -.38f, .07f, -.38f, 0f, -.24f) }, Color(0xFFF5A623))
                    drawPath(androidx.compose.ui.graphics.Path().also { ell(it, .07f, -.22f, .06f, .12f) }, Color(0xFFD7263D))
                }
            }
            "fireworks" -> {
                // five bursts taking turns: a spark rises, then bursts into a ring that falls and fades
                val period = 2.6f
                for (j in 0 until 5) {
                    val tt = t + j * period / 5
                    val k = floor(tt / period).toInt()
                    val p = tt / period - k
                    val s = (k % 97) * 13 + j * 7
                    val x0 = (.12f + .76f * rnd(s + 1)) * w
                    val y0 = (.1f + .35f * rnd(s + 2)) * h
                    val c = if ((k + j) % 2 != 0) accent else accent2
                    if (p < .2f) {
                        val q = p / .2f
                        dot(x0, h - (h - y0) * (1 - (1 - q) * (1 - q)), 5 * d, text, .7f)
                        continue
                    }
                    val e = (p - .2f) / .8f
                    val f = Math.pow((1 - e).toDouble(), 1.6).toFloat()
                    val ex = 1 - (1 - e) * (1 - e) * (1 - e)
                    for (i in 0 until 32) {
                        val ang = i / 32f * 6.283f + rnd(s + i + 3) * .3f
                        val r = (60 + 55 * rnd(s + i + 40)) * d * ex
                        val x = x0 + kotlin.math.cos(ang) * r
                        val y = y0 + sin(ang) * r + 38 * d * e * e
                        val cc = if (i % 5 != 0) c else text
                        dot(x, y, 6 * d, cc, .85f * f)
                        drawRect(a(cc, .95f * f), Offset(x - d, y - d), Size(2 * d, 2 * d))
                    }
                }
            }
            "hearts" -> for (i in 0 until n(16000f)) {
                val z = .35f + rnd(i) * .65f
                val s = (6 + 12 * z) * d
                val y = h + s - wrap(rnd(i + 2) * (h + 2 * s) + t * (10 + 22 * z) * d, h + 2 * s)
                val x = rnd(i + 1) * w + sin(t * (.5f + .5f * rnd(i + 3)) + i * 1.3f) * 18 * d
                val c = if (i % 3 != 0) accent else accent2
                if (z > .85f) dot(x, y, s * 2.2f, c, .25f * z)
                val heart = androidx.compose.ui.graphics.Path().apply {
                    moveTo(x, y + s * .55f)
                    cubicTo(x - s * 1.1f, y - s * .15f, x - s * .45f, y - s * .95f, x, y - s * .35f)
                    cubicTo(x + s * .45f, y - s * .95f, x + s * 1.1f, y - s * .15f, x, y + s * .55f)
                    close()
                }
                drawPath(heart, a(c, .2f + .45f * z))
            }
            "leaves" -> for (i in 0 until n(9000f)) {
                val z = .3f + rnd(i) * .7f
                val s = (5 + 9 * z) * d
                val y = wrap(rnd(i + 2) * (h + 40 * d) + t * (18 + 30 * z) * d, h + 40 * d) - 20 * d
                val x = wrap(rnd(i + 1) * w + sin(t * (.5f + .6f * rnd(i + 3)) + i) * 40 * d * z + t * 10 * d, w)
                val rt = t * (.8f + 1.2f * rnd(i + 4)) + i
                val fl = .45f + .55f * kotlin.math.abs(kotlin.math.cos(t * (1 + rnd(i + 5)) + i))
                val c = if (i % 3 != 0) accent else accent2
                // a pointed oval (two curves meeting at the tips), spinning and tumbling as it falls
                val leaf = androidx.compose.ui.graphics.Path().apply {
                    moveTo(-s, 0f)
                    cubicTo(-s / 3, -s * .6f, s / 3, -s * .6f, s, 0f)
                    cubicTo(s / 3, s * .6f, -s / 3, s * .6f, -s, 0f)
                    close()
                }
                withTransform({
                    translate(x, y)
                    rotate(rt * 57.29578f, Offset.Zero)
                    scale(1f, fl, Offset.Zero)
                }) { drawPath(leaf, a(c, .3f + .5f * z)) }
            }
            "embers" -> for (i in 0 until n(9000f)) {
                val z = .3f + rnd(i) * .7f
                val y = h + 10 * d - wrap(rnd(i + 2) * (h + 20 * d) + t * (25 + 45 * z) * d, h + 20 * d)
                val x = rnd(i + 1) * w + sin(t * (.7f + .8f * rnd(i + 3)) + i * 2.3f) * (20 + 20 * z) * d
                val fk = .6f + .4f * sin(t * (6 + 6 * rnd(i + 4)) + i)
                val al = (.45f + .55f * z) * fk * (.35f + .65f * (y / h).coerceIn(0f, 1f))
                val c = if (i % 4 != 0) accent else accent2
                val s = (1.5f + 1.5f * z) * d
                dot(x, y, (6 + 10 * z) * d, c, .6f * al)
                drawRect(a(text, .9f * al), Offset(x - s / 2, y - s / 2), Size(s, s))
            }
            "aurora" -> {
                // curtains of light: thin vertical strips under a slow wavy line, each fading at both ends
                val step = 5 * d
                for (b in 0 until 3) {
                    val c = if (b == 1) accent2 else accent
                    val len = h * (.28f + .08f * b)
                    var x = 0f
                    while (x < w) {
                        val u = x / w
                        val y = h * (.08f + .08f * b + .07f * sin(u * 5.5f * (1 + b * .35f) + t * .22f * (1 + b * .25f) + b * 2) +
                            .025f * sin(u * 19 + t * .6f + b))
                        val al = ((.55f + .3f * sin(u * 7 + t * .4f + b * 1.3f) + .2f * sin(u * 23 - t * .8f + b)).coerceAtLeast(0f) *
                            (.7f + .3f * sin(t * .3f + b))).coerceAtMost(1f) * .8f
                        if (al > .02f) drawRect(Brush.verticalGradient(0f to Color.Transparent, .15f to a(c, .95f * al),
                            .45f to a(c, .32f * al), 1f to Color.Transparent, startY = y, endY = y + len),
                            Offset(x, y), Size(step + .5f, len), blendMode = BlendMode.Plus)
                        x += step
                    }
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
