package app.saverelay.data

import app.saverelay.IFileService
import java.io.File
import kotlin.system.exitProcess

/**
 * The file helper Shizuku runs for SaveRelay. It runs as Android's "shell" user, which may
 * read and write Android/data, so it can reach XenDroid+'s saves. It only does plain file
 * reads and writes, and only for paths SaveRelay asks about.
 */
class FileService : IFileService.Stub() {
    override fun destroy() {
        exitProcess(0)
    }

    override fun list(path: String): String =
        File(path).listFiles()?.joinToString("\n") {
            (if (it.isDirectory) "d" else "f") + "|" + it.lastModified() + "|" + it.length() + "|" + it.name
        } ?: ""

    override fun read(path: String): ByteArray = File(path).readBytes()

    override fun write(path: String, data: ByteArray): Boolean = try {
        val f = File(path)
        f.parentFile?.mkdirs()
        f.writeBytes(data)
        true
    } catch (e: Exception) {
        false
    }

    override fun remove(path: String): Boolean = File(path).delete()
}
