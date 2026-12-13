package app.saverelay.data

import android.Manifest
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Build
import androidx.core.app.NotificationCompat
import androidx.core.app.NotificationManagerCompat
import androidx.core.content.ContextCompat
import androidx.work.Constraints
import androidx.work.CoroutineWorker
import androidx.work.ExistingPeriodicWorkPolicy
import androidx.work.NetworkType
import androidx.work.PeriodicWorkRequestBuilder
import androidx.work.WorkManager
import androidx.work.WorkerParameters
import app.saverelay.MainActivity
import app.saverelay.R
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.util.concurrent.TimeUnit

/**
 * Every 15 minutes or so (Android decides exactly when), asks the hub whether another
 * device has a save for you, and shows a notification like
 * "Wind Waker HD is ready - from Wii U". Tapping it opens SaveRelay on that game.
 *
 * It only looks at the hub (fast, no file reading), so it's light on the battery.
 */
class NewSaveChecker(ctx: Context, params: WorkerParameters) : CoroutineWorker(ctx, params) {

    override suspend fun doWork(): Result = withContext(Dispatchers.IO) {
        val settings = Settings(applicationContext)
        if (!settings.notifyNewSaves || settings.hub.isEmpty()) return@withContext Result.success()
        val platforms = (listOfNotNull(if (settings.cemuRoot != null) "wiiu" else null,
                if (settings.xendroid) "x360" else null) +
            settings.folders.map { it.platform }).distinct()
        if (platforms.isEmpty()) return@withContext Result.success()

        val saves = try {
            val c = HubClient(settings.hub)
            platforms.flatMap { c.list(it, settings.device) }
        } catch (e: HubException) {
            return@withContext Result.success()        // hub off or away from home: try next time
        }
        val fresh = saves.filter { isNewForMe(it) }
            .filter { "${it.platform}/${it.gameId}/${it.version}" !in settings.notified }
        if (fresh.isEmpty()) return@withContext Result.success()

        settings.notified = settings.notified + fresh.map { "${it.platform}/${it.gameId}/${it.version}" }
        fresh.take(5).forEach { notify(applicationContext, it) }
        Result.success()
    }

    companion object {
        private const val CHANNEL = "new_saves"
        private const val WORK = "saverelay-new-saves"
        const val EXTRA_SELECT = "select"

        /**
         * A save is worth telling you about when it was sent to you, or when a game you've
         * synced before has a newer save from another device.
         */
        fun isNewForMe(s: HubSave): Boolean =
            s.forMe || (s.baseHash.isNotEmpty() && s.hash.isNotEmpty() && s.hash != s.baseHash)

        /** Start (or stop) the background check to match the setting. */
        fun schedule(ctx: Context) {
            val wm = WorkManager.getInstance(ctx)
            if (!Settings(ctx).notifyNewSaves) {
                wm.cancelUniqueWork(WORK)
                return
            }
            val req = PeriodicWorkRequestBuilder<NewSaveChecker>(15, TimeUnit.MINUTES)
                .setConstraints(Constraints.Builder().setRequiredNetworkType(NetworkType.UNMETERED).build())
                .build()
            wm.enqueueUniquePeriodicWork(WORK, ExistingPeriodicWorkPolicy.KEEP, req)
        }

        /** Mark everything that's on the hub right now as already seen (used when you open the app). */
        fun markSeen(ctx: Context, saves: List<HubSave>) {
            val s = Settings(ctx)
            val keys = saves.filter { isNewForMe(it) }.map { "${it.platform}/${it.gameId}/${it.version}" }
            if (keys.any { it !in s.notified }) s.notified = s.notified + keys
            keys.forEach { NotificationManagerCompat.from(ctx).cancel(it.hashCode()) }
        }

        private fun notify(ctx: Context, s: HubSave) {
            if (Build.VERSION.SDK_INT >= 33 &&
                ContextCompat.checkSelfPermission(ctx, Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED
            ) return
            val nm = ctx.getSystemService(NotificationManager::class.java)
            if (Build.VERSION.SDK_INT >= 26 && nm.getNotificationChannel(CHANNEL) == null) {
                nm.createNotificationChannel(NotificationChannel(CHANNEL, "New saves", NotificationManager.IMPORTANCE_DEFAULT)
                    .apply { description = "When another device has a newer save for you" })
            }
            val key = "${s.platform}/${s.gameId}"
            val open = PendingIntent.getActivity(
                ctx, key.hashCode(),
                Intent(ctx, MainActivity::class.java).putExtra(EXTRA_SELECT, key)
                    .addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP or Intent.FLAG_ACTIVITY_CLEAR_TOP),
                PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE,
            )
            val text = if (s.forMe) "${s.device} sent it to you. Tap to download." else "Newer save from ${s.device}. Tap to download."
            val n = NotificationCompat.Builder(ctx, CHANNEL)
                .setSmallIcon(R.drawable.ic_notification)
                .setContentTitle("${s.name} is ready")
                .setContentText(text)
                .setColor(0xFF5B8CFF.toInt())
                .setContentIntent(open)
                .setAutoCancel(true)
                .build()
            runCatching { NotificationManagerCompat.from(ctx).notify("$key/${s.version}".hashCode(), n) }
        }
    }
}
