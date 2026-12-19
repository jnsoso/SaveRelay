package app.saverelay.data

import java.net.HttpURLConnection
import java.net.URL

/**
 * Themes: a few colours, a background pattern and a corner style. The list comes from the hub
 * (built-in, community gallery and the ones you made), or straight from GitHub when the hub
 * isn't around. A theme can also be pasted in as a code ("SR1-...") from the hub's theme maker.
 */
object Themes {
    val PATTERNS = listOf("none", "dots", "grid", "scanlines", "stars", "diagonal")
    val CORNERS = listOf("sharp", "normal", "round")
    /** Animated backgrounds, drawn in the theme's colours (see ThemeEffect, and srFx on the hub). */
    val EFFECTS = listOf("none", "stars", "snow", "bubbles", "fireflies", "rain", "aurora", "code",
        "fireworks", "hearts", "leaves", "embers", "clovers", "spooky", "festive", "harvest")
    /** The hub's theme that follows the calendar (Christmas, Halloween, the seasons...): refreshed from the hub. */
    const val AUTO = "Seasons & holidays"

    /** colours: bg, surface, surface2, border, text, muted, faint, accent, accent2 (0xRRGGBB). */
    data class Theme(val name: String, val author: String, val colours: List<Int>, val pattern: String,
                     val corners: String, val source: String = "builtin", val effect: String = "none") {
        /** One line for saving in Settings (same as the hub's /api/themes lines). */
        fun line() = (listOf("T", source, name, author) + colours.map { "%06x".format(it) } + listOf(pattern, corners, effect))
            .joinToString("\t")
    }

    private fun t(name: String, hex: String, pattern: String = "none", corners: String = "normal", effect: String = "none") =
        Theme(name, "SaveRelay", hex.split(" ").map { it.toInt(16) }, pattern, corners, effect = effect)

    val BUILTIN = listOf(
        t("SaveRelay", "07080a 101216 181b21 22262e f2f4f8 8a919e 525865 5b8cff 34d399"),
        t("OLED", "000000 0a0a0a 141414 1c1c1c f5f5f7 8e8e93 48484a 3d7eff 34d399"),
        t("Midnight Arcade", "0b0618 150d2b 1e1440 2e2158 f5f0ff a99bd1 6b5f8f ff4fd8 4fe3ff", "grid"),
        t("Retro Terminal", "030a05 07140b 0c1f12 143a20 b6ffc8 5fbf7a 357a48 39ff6a a8ff3e", "scanlines", "sharp", "code"),
        t("Deep Ocean", "03101a 06192a 0a2338 123450 e8f6ff 8cb3cc 4f7287 2ec4ff 5effc4", "dots", "round", "bubbles"),
        t("Sunset Drive", "140a0f 23121a 2f1822 43222f fff3ec d1a99a 8a6458 ff7a45 ffc145", "diagonal", "round"),
        t("Starfield", "05060d 0d0f1d 141729 22263f eef0ff 9196b8 565a7a 8f7bff ffd166", "none", "normal", "stars"),
        t("Northern Lights", "040a10 0a1520 101d2b 1a2b3d eaf6ff 8fa8bd 566b7e 3ee6a8 9b7bff", "none", "round", "aurora"),
        t("First Snow", "0a0e16 121826 1a2234 26304a f0f5ff 9aa6c2 5f6a85 8ec5ff e6f0ff", "none", "round", "snow"),
        t("Forest Night", "070d09 0f1912 16241a 223527 eef7ef 92a896 56685a 7ed957 f2c14e", "dots", "normal", "fireflies"),
        t("Bubblegum", "1a0b16 2a1224 381830 4d2343 fff0fa d6a3c6 8f6383 ff8ad8 8ad8ff", "dots", "round"),
        t("Paper", "f4f1ea ffffff ece7dc d8d1c2 1f1d1a 6b655a 9c9586 3b6cf6 16a36a"),
    )
    val DEFAULT = BUILTIN[0]

    /** A line from the hub's /api/themes (or from Settings). */
    fun parseLine(line: String): Theme? {
        val f = line.split('\t')
        if (f.size < 15 || f[0] != "T") return null
        val cols = f.subList(4, 13).map { it.toIntOrNull(16) ?: return null }
        return Theme(f[2].take(24), f[3].take(20), cols, f[13].takeIf { it in PATTERNS } ?: "none",
            f[14].takeIf { it in CORNERS } ?: "normal", f[1], f.getOrNull(15)?.takeIf { it in EFFECTS } ?: "none")
    }

    /** A theme code from the hub's theme maker: "SR1-" + base64url(9 colours, pattern*3+corners, name \0 author). */
    fun parseCode(text: String): Theme? {
        val m = Regex("SR1-([A-Za-z0-9_-]+)").find(text.replace(Regex("\\s"), "")) ?: return null
        val b = runCatching { java.util.Base64.getUrlDecoder().decode(m.groupValues[1]) }.getOrNull() ?: return null
        if (b.size < 28 || (b[27].toInt() and 0xff) >= PATTERNS.size * 3) return null
        val cols = (0 until 9).map { i -> ((b[i * 3].toInt() and 0xff) shl 16) or ((b[i * 3 + 1].toInt() and 0xff) shl 8) or (b[i * 3 + 2].toInt() and 0xff) }
        val pc = b[27].toInt() and 0xff
        // name \0 author, then (newer codes) \0 and the animated background's number
        val rest = String(b, 28, b.size - 28, Charsets.ISO_8859_1).split('\u0000', limit = 3)
        val fx = rest.getOrNull(2)?.firstOrNull()?.code?.let { EFFECTS.getOrNull(it) } ?: "none"
        return Theme(rest[0].take(24).ifBlank { "My theme" }, rest.getOrElse(1) { "" }.take(20).ifBlank { "someone" },
            cols, PATTERNS[pc / 3], CORNERS[pc % 3], "code", fx)
    }

    private fun fetch(url: String): String {
        val c = (URL(url).openConnection() as HttpURLConnection).apply {
            connectTimeout = 6000; readTimeout = 6000
            setRequestProperty("User-Agent", "SaveRelay-Android")
        }
        try {
            if (c.responseCode != 200) throw Exception("HTTP ${c.responseCode}")
            return c.inputStream.bufferedReader().readText()
        } finally {
            c.disconnect()
        }
    }

    /** Every theme to pick from: the hub's list, else the built-in ones plus the gallery on GitHub. */
    fun load(hub: String?): List<Theme> {
        if (!hub.isNullOrEmpty()) runCatching {
            val list = fetch("http://$hub/api/themes").lines().mapNotNull { parseLine(it) }
            if (list.isNotEmpty()) return list
        }
        val gallery = runCatching {
            val arr = org.json.JSONArray(fetch("https://raw.githubusercontent.com/${GitHubUpdates.REPO}/main/themes/gallery.json"))
            (0 until arr.length()).mapNotNull { i ->
                val o = arr.getJSONObject(i)
                val keys = listOf("bg", "surface", "surface2", "border", "text", "muted", "faint", "accent", "accent2")
                val cols = keys.map { k -> o.optString(k).removePrefix("#").toIntOrNull(16) ?: return@mapNotNull null }
                Theme(o.optString("name").take(24), o.optString("author").take(20), cols,
                    o.optString("pattern").takeIf { it in PATTERNS } ?: "none",
                    o.optString("corners").takeIf { it in CORNERS } ?: "normal", "gallery",
                    o.optString("effect").takeIf { it in EFFECTS } ?: "none")
            }
        }.getOrDefault(emptyList())
        return BUILTIN + gallery
    }
}
