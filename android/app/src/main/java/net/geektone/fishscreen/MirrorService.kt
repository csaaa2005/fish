package net.geektone.fishscreen

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.Service
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder

/**
 * 投屏用的前台服务（Android 14+ 的 MediaProjection 必须在前台服务里用）。
 * 只负责把进程挂在 FGS；真正的 ImageReader / 发送在 MainActivity 的 Compose 里。
 */
class MirrorService : Service() {
    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        val nm = getSystemService(NotificationManager::class.java)
        nm.createNotificationChannel(
            NotificationChannel("mirror", "投屏", NotificationManager.IMPORTANCE_LOW)
        )
        val n: Notification = Notification.Builder(this, "mirror")
            .setContentTitle("Fish 副屏 · 投屏中")
            .setContentText("正在把手机屏幕发送到鱼缸")
            .setSmallIcon(android.R.drawable.ic_menu_camera)
            .build()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            startForeground(1, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION)
        } else {
            startForeground(1, n)
        }
        return START_NOT_STICKY
    }
}
