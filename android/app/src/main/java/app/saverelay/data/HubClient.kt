package app.saverelay.data

import java.io.ByteArrayOutputStream
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.HttpURLConnection
import java.net.InetAddress
import java.net.URL
import java.net.URLEncoder

data class HubSave(
    val platform: String,
    val gameId: String,
    val name: String,
    val version: Int,
    val time: Long,
    val size: Long,
    val device: String,
    val hash: String,
    val forMe: Boolean = false,   // someone chose "Send to" this device
    val baseHash: String = "",    // fingerprint of the version this device last synced
)

data class Destination(val id: String, val label: String, val kind: String)   // kind: hub | device | pc

data class HubVersion(val id: Int, val time: Long, val device: String, val size: Long, val hash: String, val label: String = "")

class HubException(message: String) : Exception(message)

/** Talks to the SaveRelay Hub. All calls block - run them on Dispatchers.IO. */
class HubClient(private val address: String) {

    private fun url(path: String) = URL("http://$address$path")

    private fun request(path: String, method: String = "GET", body: ByteArray? = null): ByteArray {
        val conn = try {
            (url(path).openConnection() as HttpURLConnection).apply {
                connectTimeout = 6000
                readTimeout = 30000
                requestMethod = method
                setRequestProperty("User-Agent", "SaveRelay-Android/1")
                if (body != null) {
                    doOutput = true
                    setRequestProperty("Content-Type", "application/x-tar")
                    setFixedLengthStreamingMode(body.size)
                }
            }
        } catch (e: Exception) {
            throw HubException("Bad hub address: $address")
        }
        try {
            if (body != null) conn.outputStream.use { it.write(body) }
            val code = conn.responseCode
            val stream = if (code in 200..299) conn.inputStream else conn.errorStream
            val bytes = stream?.use { s ->
                val out = ByteArrayOutputStream()
                s.copyTo(out)
                out.toByteArray()
            } ?: ByteArray(0)
            if (code !in 200..299) {
                val msg = String(bytes).trim().removePrefix("ERR ").ifBlank { "HTTP $code" }
                throw HubException(msg)
            }
            return bytes
        } catch (e: HubException) {
            throw e
        } catch (e: Exception) {
            throw HubException("Can't reach the hub at $address")
        } finally {
            conn.disconnect()
        }
    }

    fun ping(): Boolean = try {
        String(request("/api/ping")).startsWith("SAVERELAY")
    } catch (e: HubException) {
        false
    }

    fun hello(device: String, platforms: List<String>, label: String) {
        request("/api/hello?device=${enc(device)}&platforms=${enc(platforms.joinToString(","))}&label=${enc(label)}")
    }

    fun list(platform: String, device: String = ""): List<HubSave> =
        String(request("/api/list/$platform?device=${enc(device)}")).lines().mapNotNull { line ->
            val f = line.split('|')
            if (f.size < 6) return@mapNotNull null
            HubSave(platform, f[0], f[1], f[2].toIntOrNull() ?: 0, f[3].toLongOrNull() ?: 0,
                f[4].toLongOrNull() ?: 0, f[5], f.getOrElse(6) { "" }, f.getOrElse(7) { "0" } == "1", f.getOrElse(8) { "" })
        }

    /** Game names the hub knows for a system (the Xbox 360 shares Aurora's whole game list). */
    fun names(platform: String): Map<String, String> =
        String(request("/api/names/${enc(platform)}")).lines().mapNotNull { line ->
            val i = line.indexOf('|')
            if (i <= 0) null else line.substring(0, i).uppercase() to line.substring(i + 1)
        }.toMap()

    /** Other places a save for this system can be sent to. */
    fun destinations(platform: String, exclude: String): List<Destination> =
        String(request("/api/devices?platform=${enc(platform)}&exclude=${enc(exclude)}")).lines().mapNotNull { line ->
            val f = line.split('|')
            if (f.size < 4) null else Destination(f[0], f[1], if (f[3] == "pc") "pc" else "device")
        }

    fun versions(platform: String, gameId: String): List<HubVersion> {
        val json = org.json.JSONObject(String(request("/api/versions/$platform/$gameId")))
        val arr = json.getJSONArray("versions")
        return (0 until arr.length()).map {
            val v = arr.getJSONObject(it)
            HubVersion(v.getInt("id"), v.getLong("time"), v.optString("device"), v.optLong("size"), v.optString("hash"), v.optString("label"))
        }.reversed()
    }

    fun download(platform: String, gameId: String, version: Int? = null, device: String = ""): ByteArray =
        request("/api/save/$platform/$gameId" + (version?.let { "/$it" } ?: "") + "?device=${enc(device)}" + layout(platform))

    // Xbox 360 saves on Android (XenDroid+) are unpacked files; the hub converts to and from 360 saves.
    private fun layout(platform: String) = if (platform == "x360") "&layout=unpacked" else ""

    /** Returns the newer version's number, or null if this app is up to date. */
    fun checkUpdate(target: String, have: String): String? {
        val reply = String(request("/api/update?target=${enc(target)}&have=${enc(have)}")).trim()
        return if (reply.startsWith("UPDATE ")) reply.removePrefix("UPDATE ").substringBefore('|') else null
    }

    fun downloadUpdate(target: String): ByteArray = request("/api/update/$target")

    /** What's being played right now on other devices: (device label, game name, start time). */
    fun nowPlaying(): List<Triple<String, String, Long>> =
        String(request("/api/nowplaying")).lines().mapNotNull { line ->
            val f = line.split('|')
            if (f.size < 6) null else Triple(f[1], f[4], f[5].toLongOrNull() ?: 0L)
        }

    fun playtime(platform: String, gameId: String, device: String, start: Long, seconds: Long) {
        request("/api/playtime?platform=${enc(platform)}&game=${enc(gameId)}&device=${enc(device)}&start=$start&seconds=$seconds")
    }

    /** The game's real icon (taken from a save), or null. */
    fun icon(platform: String, gameId: String): ByteArray? = try {
        request("/api/icon/$platform/$gameId")
    } catch (e: HubException) {
        null
    }

    /** Play time per game: "platform/game" -> total seconds. */
    fun playtime(): Map<String, Long> =
        String(request("/api/stats")).lines().mapNotNull { line ->
            val f = line.split('|')
            if (f.size < 3) null else "${f[0]}/${f[1].lowercase()}" to (f[2].toLongOrNull() ?: 0L)
        }.toMap()

    fun upload(platform: String, gameId: String, name: String, device: String, tar: ByteArray,
               target: String = "", label: String = "", force: Boolean = false): Int {
        val q = "name=" + enc(name) + "&device=" + enc(device) + "&target=" + enc(target) + "&label=" + enc(label) +
            (if (force) "&force=1" else "") + layout(platform)
        val reply = String(request("/api/save/$platform/$gameId?$q", "POST", tar)).trim()
        return reply.removePrefix("OK ").toIntOrNull() ?: throw HubException(reply)
    }

    companion object {
        private fun enc(s: String) = URLEncoder.encode(s, "UTF-8").replace("+", "%20")

        /** Find a hub on the local network (it answers UDP broadcasts on port 8643). */
        fun discover(timeoutMs: Int = 1500): String? {
            return try {
                DatagramSocket().use { s ->
                    s.broadcast = true
                    s.soTimeout = timeoutMs
                    val msg = "SAVERELAY?".toByteArray()
                    repeat(3) {
                        s.send(DatagramPacket(msg, msg.size, InetAddress.getByName("255.255.255.255"), 8643))
                        try {
                            val buf = ByteArray(64)
                            val p = DatagramPacket(buf, buf.size)
                            s.receive(p)
                            val reply = String(p.data, 0, p.length).trim()
                            val port = reply.removePrefix("SAVERELAY ").toIntOrNull()
                            if (port != null) return "${p.address.hostAddress}:$port"
                        } catch (_: java.net.SocketTimeoutException) {
                        }
                    }
                    null
                }
            } catch (e: Exception) {
                null
            }
        }
    }
}
