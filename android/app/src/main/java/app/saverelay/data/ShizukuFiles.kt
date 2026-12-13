package app.saverelay.data

import android.content.ComponentName
import android.content.Context
import android.content.ServiceConnection
import android.content.pm.PackageManager
import android.os.IBinder
import app.saverelay.IFileService
import rikka.shizuku.Shizuku
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit

/**
 * Shizuku lets SaveRelay into other apps' Android/data folders (Android 13 blocks that for
 * normal apps). You start Shizuku once after each restart; SaveRelay then asks it for a
 * small file helper (FileService) that does the reading and writing.
 */
object ShizukuFiles {
    const val PACKAGE = "moe.shizuku.privileged.api"
    private const val REQUEST = 4242

    enum class State { NOT_INSTALLED, NOT_RUNNING, NEEDS_PERMISSION, READY }

    @Volatile private var service: IFileService? = null

    fun state(ctx: Context): State {
        val installed = runCatching { ctx.packageManager.getPackageInfo(PACKAGE, 0) }.isSuccess
        val running = runCatching { Shizuku.pingBinder() }.getOrDefault(false)
        if (!running) return if (installed) State.NOT_RUNNING else State.NOT_INSTALLED
        if (runCatching { Shizuku.isPreV11() }.getOrDefault(true)) return State.NOT_RUNNING
        val ok = runCatching { Shizuku.checkSelfPermission() == PackageManager.PERMISSION_GRANTED }.getOrDefault(false)
        return if (ok) State.READY else State.NEEDS_PERMISSION
    }

    fun requestPermission() {
        runCatching { Shizuku.requestPermission(REQUEST) }
    }

    fun onPermissionResult(listener: (Boolean) -> Unit) {
        runCatching {
            Shizuku.addRequestPermissionResultListener { code, result ->
                if (code == REQUEST) listener(result == PackageManager.PERMISSION_GRANTED)
            }
        }
    }

    private val args by lazy {
        Shizuku.UserServiceArgs(ComponentName("app.saverelay", FileService::class.java.name))
            .daemon(false).processNameSuffix("files").debuggable(false).version(1)
    }

    /** The file helper, starting it if needed. Null if Shizuku isn't running or allowed. Don't call on the main thread. */
    fun get(ctx: Context): IFileService? {
        service?.let { s -> if (s.asBinder().pingBinder()) return s }
        service = null
        if (state(ctx) != State.READY) return null
        val ready = CountDownLatch(1)
        val conn = object : ServiceConnection {
            override fun onServiceConnected(name: ComponentName?, binder: IBinder?) {
                if (binder != null && binder.pingBinder()) service = IFileService.Stub.asInterface(binder)
                ready.countDown()
            }
            override fun onServiceDisconnected(name: ComponentName?) {
                service = null
            }
        }
        runCatching { Shizuku.bindUserService(args, conn) }.onFailure { return null }
        ready.await(8, TimeUnit.SECONDS)
        return service
    }
}
