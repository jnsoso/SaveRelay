package app.saverelay.data

import java.net.HttpURLConnection
import java.net.URL

/**
 * Updates straight from GitHub, for when the hub isn't reachable (away from home, PC off).
 * Android has its own internet, so unlike the consoles it doesn't need the hub for this.
 * Only reads public release info; nothing about you or your saves is sent.
 */
object GitHubUpdates {
    // Forks: point this at your own repo (same as UPDATE_REPO in hub/saverelay_hub.py).
    const val REPO = "jnsoso/SaveRelay"
    private const val APK = "SaveRelay-Android.apk"

    data class Release(val version: String, val apkUrl: String)

    private fun get(url: String, timeoutMs: Int): HttpURLConnection =
        (URL(url).openConnection() as HttpURLConnection).apply {
            connectTimeout = timeoutMs
            readTimeout = timeoutMs
            instanceFollowRedirects = true
            setRequestProperty("Accept", "application/vnd.github+json")
            setRequestProperty("User-Agent", "SaveRelay-Android")
        }

    /** The newest release (betas included) if it's newer than [have] and has an APK, else null. */
    fun check(have: String): Release? {
        val c = get("https://api.github.com/repos/$REPO/releases?per_page=10", 8000)
        try {
            if (c.responseCode != 200) return null
            val arr = org.json.JSONArray(c.inputStream.bufferedReader().readText())
            var best: Release? = null
            for (i in 0 until arr.length()) {
                val r = arr.getJSONObject(i)
                if (r.optBoolean("draft")) continue
                val v = r.optString("tag_name").removePrefix("v")
                val assets = r.optJSONArray("assets") ?: continue
                val apk = (0 until assets.length()).map { assets.getJSONObject(it) }
                    .firstOrNull { it.optString("name") == APK } ?: continue
                if (best == null || compareVersions(v, best.version) > 0)
                    best = Release(v, apk.optString("browser_download_url"))
            }
            return best?.takeIf { compareVersions(it.version, have) > 0 && it.apkUrl.isNotEmpty() }
        } finally {
            c.disconnect()
        }
    }

    fun download(url: String): ByteArray {
        val c = get(url, 30000)
        try {
            if (c.responseCode != 200) throw Exception("GitHub said ${c.responseCode}")
            return c.inputStream.readBytes()
        } finally {
            c.disconnect()
        }
    }

    /** "1.0.0-beta.5" vs "1.0.0-beta.4" (> 0 if a is newer). A full release beats its betas. */
    fun compareVersions(a: String, b: String): Int {
        fun parts(v: String): Pair<List<Int>, List<String>?> {
            val core = v.substringBefore('-').split('.').map { it.toIntOrNull() ?: 0 }
            val pre = if ('-' in v) v.substringAfter('-').split('.') else null
            return core to pre
        }
        val (ca, pa) = parts(a)
        val (cb, pb) = parts(b)
        for (i in 0 until maxOf(ca.size, cb.size)) {
            val d = (ca.getOrElse(i) { 0 }).compareTo(cb.getOrElse(i) { 0 })
            if (d != 0) return d
        }
        if (pa == null || pb == null) return if (pa == pb) 0 else if (pa == null) 1 else -1
        for (i in 0 until maxOf(pa.size, pb.size)) {
            val x = pa.getOrNull(i) ?: return -1
            val y = pb.getOrNull(i) ?: return 1
            val xi = x.toIntOrNull()
            val yi = y.toIntOrNull()
            val d = if (xi != null && yi != null) xi.compareTo(yi) else x.compareTo(y)
            if (d != 0) return d
        }
        return 0
    }
}
