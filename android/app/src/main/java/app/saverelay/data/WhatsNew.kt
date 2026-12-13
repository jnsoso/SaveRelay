package app.saverelay.data

import java.net.HttpURLConnection
import java.net.URL

/**
 * "What's new": SaveRelay's changelog, read straight from GitHub (works away from home too),
 * or from the hub if GitHub can't be reached. Only released versions, newest first.
 */
object WhatsNew {
    data class Change(val title: String, val detail: String)
    data class Group(val name: String, val changes: List<Change>)
    data class Version(val version: String, val title: String, val groups: List<Group>) {
        val count get() = groups.sumOf { it.changes.size }
    }

    fun load(hub: String?): List<Version> {
        runCatching {
            val md = fetch("https://raw.githubusercontent.com/${GitHubUpdates.REPO}/main/CHANGELOG.md")
            parseMarkdown(md).takeIf { it.isNotEmpty() }?.let { return it }
        }
        if (!hub.isNullOrEmpty()) runCatching {
            parseHubText(fetch("http://$hub/api/whats-new?limit=10")).takeIf { it.isNotEmpty() }?.let { return it }
        }
        throw Exception("Couldn't load the list of changes. Check your internet or the hub, then try again.")
    }

    private fun fetch(url: String): String {
        val c = (URL(url).openConnection() as HttpURLConnection).apply {
            connectTimeout = 8000; readTimeout = 8000
            setRequestProperty("User-Agent", "SaveRelay-Android")
        }
        try {
            if (c.responseCode != 200) throw Exception("HTTP ${c.responseCode}")
            return c.inputStream.bufferedReader().readText()
        } finally {
            c.disconnect()
        }
    }

    private class Builder(val version: String, val title: String) {
        val groups = mutableListOf<Pair<String, MutableList<Change>>>()
        fun group(name: String) = mutableListOf<Change>().also { groups.add(name to it) }
        fun build() = Version(version, title, groups.filter { it.second.isNotEmpty() }.map { Group(it.first, it.second) })
    }

    private fun released(list: List<Builder>) =
        list.map { it.build() }.filter { it.version.firstOrNull()?.isDigit() == true && it.count > 0 }

    /** CHANGELOG.md: "## 1.2.3 - title", "### New", "- **Title.** detail" (detail may wrap). */
    fun parseMarkdown(md: String): List<Version> {
        val out = mutableListOf<Builder>()
        var group: MutableList<Change>? = null
        var item: StringBuilder? = null
        fun flush() {
            val text = item?.toString()?.trim() ?: return
            item = null
            val m = Regex("""^\*\*(.+?)\*\*[:.]?\s*(.*)$""").find(text)
            val change = if (m != null) Change(m.groupValues[1].trimEnd('.', ':'), m.groupValues[2]) else Change(text, "")
            (group ?: out.lastOrNull()?.group("Changes")?.also { group = it })?.add(change)
        }
        for (line in md.lines()) {
            when {
                line.startsWith("## ") -> {
                    flush()
                    val (v, t) = line.removePrefix("## ").trim().split(" - ", limit = 2).let { it[0] to it.getOrElse(1) { "" } }
                    out.add(Builder(v.trim(), t.trim()))
                    group = null
                }
                out.isEmpty() -> {}
                line.startsWith("### ") -> { flush(); group = out.last().group(line.removePrefix("### ").trim()) }
                line.startsWith("- ") -> { flush(); item = StringBuilder(line.removePrefix("- ")) }
                line.startsWith("  ") && item != null -> item!!.append(' ').append(line.trim())
                line.isBlank() -> flush()
            }
        }
        flush()
        return released(out).map { v ->
            v.copy(groups = v.groups.map { g -> g.copy(changes = g.changes.map { Change(clean(it.title), clean(it.detail)) }) })
        }
    }

    /** The hub's /api/whats-new: "V\tversion\ttitle", "G\tNew", "I\ttitle\tdetail". */
    fun parseHubText(text: String): List<Version> {
        val out = mutableListOf<Builder>()
        var group: MutableList<Change>? = null
        for (line in text.lines()) {
            val f = line.split('\t')
            when (f[0]) {
                "V" -> { out.add(Builder(f.getOrElse(1) { "" }, f.getOrElse(2) { "" })); group = null }
                "G" -> group = out.lastOrNull()?.group(f.getOrElse(1) { "" })
                "I" -> group?.add(Change(f.getOrElse(1) { "" }, f.getOrElse(2) { "" }))
            }
        }
        return released(out)
    }

    private fun clean(s: String) = s.replace("**", "").replace("`", "")
}
