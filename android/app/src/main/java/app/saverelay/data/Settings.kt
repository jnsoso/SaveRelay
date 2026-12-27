package app.saverelay.data

import android.content.Context
import android.net.Uri
import android.os.Build
import org.json.JSONArray
import org.json.JSONObject

data class FolderSetup(val uri: String, val platform: String, val label: String)

class Settings(ctx: Context) {
    private val p = ctx.getSharedPreferences("saverelay", Context.MODE_PRIVATE)

    var hub: String
        get() = p.getString("hub", "") ?: ""
        set(v) = p.edit().putString("hub", v).apply()

    /** How this device is shown on the hub and other devices: the name you typed, else the model. */
    val deviceLabel: String
        get() = p.getString("device", null) ?: (android.os.Build.MODEL ?: "Android")

    var device: String
        get() = p.getString("device", null) ?: defaultDevice()
        set(v) = p.edit().putString("device", v.trim().ifEmpty { defaultDevice() }).apply()

    var autoInstall: Boolean
        get() = p.getBoolean("autoInstall", true)
        set(v) = p.edit().putBoolean("autoInstall", v).apply()

    var uploadAfterPlaying: Boolean
        get() = p.getBoolean("uploadAfterPlaying", true)
        set(v) = p.edit().putBoolean("uploadAfterPlaying", v).apply()

    var notifyNewSaves: Boolean
        get() = p.getBoolean("notifyNewSaves", true)
        set(v) = p.edit().putBoolean("notifyNewSaves", v).apply()

    /** Consoles folded away in the game list (tap a console's heading to fold it). */
    var folded: Set<String>
        get() = p.getStringSet("folded", emptySet()) ?: emptySet()
        set(v) = p.edit().putStringSet("folded", v.toSet()).apply()

    /** Saves we've already told you about ("platform/game/version"), so each one is announced once. */
    var notified: Set<String>
        get() = p.getStringSet("notified", emptySet()) ?: emptySet()
        set(v) = p.edit().putStringSet("notified", v.toList().takeLast(300).toSet()).apply()

    var askedNotifyPermission: Boolean
        get() = p.getBoolean("askedNotify", false)
        set(v) = p.edit().putBoolean("askedNotify", v).apply()

    var dualScreen: Boolean
        get() = p.getBoolean("dualScreen", true)
        set(v) = p.edit().putBoolean("dualScreen", v).apply()

    var cemuRoot: Uri?
        get() = p.getString("cemu", null)?.let(Uri::parse)
        set(v) = p.edit().putString("cemu", v?.toString()).apply()

    /** XenDroid+ (Xbox 360) turned on; it's reached through Shizuku, so there's no folder to pick. */
    var xendroid: Boolean
        get() = p.getBoolean("xendroid", false)
        set(v) = p.edit().putBoolean("xendroid", v).apply()

    /** Dolphin and PPSSPP through Shizuku (their folders are in Android/data), no folder to pick. */
    var dolphinShizuku: Boolean
        get() = p.getBoolean("dolphin_shizuku", false)
        set(v) = p.edit().putBoolean("dolphin_shizuku", v).apply()

    var ppssppShizuku: Boolean
        get() = p.getBoolean("ppsspp_shizuku", false)
        set(v) = p.edit().putBoolean("ppsspp_shizuku", v).apply()

    /** How much the background picture is dimmed, 0..85 (the picture itself is a file: see AppViewModel). */
    var pictureDim: Int
        get() = p.getInt("picture_dim", 40)
        set(v) = p.edit().putInt("picture_dim", v).apply()

    /** The theme picked on this device (a line like the hub's /api/themes), empty = SaveRelay's own. */
    var theme: String
        get() = p.getString("theme", "") ?: ""
        set(v) = p.edit().putString("theme", v).apply()

    var folders: List<FolderSetup>
        get() {
            val arr = JSONArray(p.getString("folders", "[]"))
            return (0 until arr.length()).map {
                val o = arr.getJSONObject(it)
                FolderSetup(o.getString("uri"), o.getString("platform"), o.getString("label"))
            }
        }
        set(v) {
            val arr = JSONArray()
            v.forEach { arr.put(JSONObject().put("uri", it.uri).put("platform", it.platform).put("label", it.label)) }
            p.edit().putString("folders", arr.toString()).apply()
        }

    companion object {
        fun defaultDevice(): String =
            (Build.MODEL ?: "android").lowercase().replace(Regex("[^a-z0-9]+"), "-").trim('-').take(40).ifEmpty { "android" }
    }
}

/** Systems people can pick for a simple save folder. */
val FOLDER_SYSTEMS = listOf(
    "gc" to "GameCube (Dolphin folder)",
    "wii" to "Wii (Dolphin folder)",
    "psp" to "PSP (PPSSPP folder)",
    "ps1" to "PS1 memory cards",
    "ps2" to "PS2 memory cards",
    "n64" to "N64",
    "gba" to "Game Boy Advance",
    "nds" to "Nintendo DS",
    "snes" to "SNES",
    "retroarch" to "RetroArch (all systems)",
)

val PLATFORM_NAMES = mapOf(
    "wiiu" to "Wii U", "x360" to "Xbox 360", "ps3" to "PS3", "ps4" to "PS4", "gc" to "GameCube",
    "wii" to "Wii", "psp" to "PSP", "ps1" to "PS1", "ps2" to "PS2", "n64" to "N64", "gba" to "GBA",
    "nds" to "DS", "snes" to "SNES", "3ds" to "3DS", "switch" to "Switch", "retroarch" to "RetroArch", "vita" to "PS Vita", "pc" to "PC",
)
