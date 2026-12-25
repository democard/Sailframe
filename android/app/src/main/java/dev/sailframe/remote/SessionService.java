package dev.sailframe.remote;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;

/**
 * Keeps an active remote session and its audio stream alive when the activity
 * moves to the background. Exposes a single tap-to-return notification plus a
 * disconnect action.
 */
public final class SessionService extends Service {
    private static final String CHANNEL_ID = "sailframe_session";
    private static final int NOTIF_ID = 1001;
    private static final String EXTRA_DEVICE_ID = "device_id";
    private static final String ACTION_DISCONNECT = "dev.sailframe.remote.action.DISCONNECT";

    private static volatile Runnable disconnectCallback;

    static void start(Context context, String deviceId, Runnable onDisconnect) {
        if (context == null) return;
        disconnectCallback = onDisconnect;
        Intent intent = new Intent(context, SessionService.class)
                .putExtra(EXTRA_DEVICE_ID, deviceId == null ? "" : deviceId);
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                context.startForegroundService(intent);
            } else {
                context.startService(intent);
            }
        } catch (RuntimeException ignored) {
        }
    }

    static void stop(Context context) {
        disconnectCallback = null;
        if (context == null) return;
        try {
            context.stopService(new Intent(context, SessionService.class));
        } catch (RuntimeException ignored) {
        }
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent != null && ACTION_DISCONNECT.equals(intent.getAction())) {
            Runnable cb = disconnectCallback;
            disconnectCallback = null;
            if (cb != null) new Handler(Looper.getMainLooper()).post(cb);
            stopForeground(STOP_FOREGROUND_REMOVE);
            stopSelf();
            return START_NOT_STICKY;
        }
        String deviceId = intent == null ? "" : intent.getStringExtra(EXTRA_DEVICE_ID);
        ensureChannel();
        Notification notification = buildNotification(deviceId == null ? "" : deviceId);
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                startForeground(NOTIF_ID, notification,
                        ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK);
            } else {
                startForeground(NOTIF_ID, notification);
            }
        } catch (RuntimeException ignored) {
            stopSelf();
        }
        return START_NOT_STICKY;
    }

    @Override
    public void onDestroy() {
        stopForeground(STOP_FOREGROUND_REMOVE);
        super.onDestroy();
    }

    private void ensureChannel() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) return;
        NotificationManager manager = getSystemService(NotificationManager.class);
        if (manager == null || manager.getNotificationChannel(CHANNEL_ID) != null) return;
        NotificationChannel channel = new NotificationChannel(
                CHANNEL_ID, "远控后台连接", NotificationManager.IMPORTANCE_LOW);
        channel.setShowBadge(false);
        channel.enableVibration(false);
        channel.setSound(null, null);
        manager.createNotificationChannel(channel);
    }

    private Notification buildNotification(String deviceId) {
        String formatted = deviceId.length() == 9
                ? deviceId.substring(0, 3) + " " + deviceId.substring(3, 6) + " " + deviceId.substring(6)
                : deviceId;
        String text = formatted.isEmpty()
                ? "远控连接保持中 · 点此返回"
                : "已连接电脑 " + formatted + " · 点此返回";

        Intent openIntent = new Intent(this, MainActivity.class)
                .addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP | Intent.FLAG_ACTIVITY_CLEAR_TOP);
        int piFlags = PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE;
        PendingIntent openPending = PendingIntent.getActivity(this, 0, openIntent, piFlags);

        Intent stopIntent = new Intent(this, SessionService.class).setAction(ACTION_DISCONNECT);
        PendingIntent stopPending = PendingIntent.getService(this, 1, stopIntent, piFlags);

        Notification.Builder builder = Build.VERSION.SDK_INT >= Build.VERSION_CODES.O
                ? new Notification.Builder(this, CHANNEL_ID)
                : new Notification.Builder(this);
        return builder
                .setSmallIcon(R.drawable.sail)
                .setContentTitle("Sailframe 远控连接中")
                .setContentText(text)
                .setContentIntent(openPending)
                .setOngoing(true)
                .setOnlyAlertOnce(true)
                .addAction(new Notification.Action.Builder(
                        R.drawable.ic_exit, "断开连接", stopPending).build())
                .build();
    }
}
