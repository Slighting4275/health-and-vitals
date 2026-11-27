package org.healthvitals.bridge;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.Service;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.IBinder;
import android.util.Log;

public class BridgeService extends Service {
    private static final String TAG = "BridgeService";
    private static final String CHANNEL_ID = "health_bridge_channel";
    private static final int NOTIF_ID = 1001;

    private HealthBridgeServer server;

    @Override
    public void onCreate() {
        super.onCreate();
        createNotificationChannel();
        Notification notification = new Notification.Builder(this, CHANNEL_ID)
                .setContentTitle("Google Health Direct Bridge")
                .setContentText("Listening on Wi-Fi/LAN port 8989 and Bluetooth RFCOMM")
                .setSmallIcon(android.R.drawable.ic_dialog_info)
                .setOngoing(true)
                .build();

        try {
            startForeground(NOTIF_ID, notification, ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE);
        } catch (Exception e) {
            Log.w(TAG, "Unable to enter foreground mode: " + e.getMessage(), e);
            stopSelf();
            return;
        }

        server = new HealthBridgeServer(this);
        server.start();
        Log.i(TAG, "BridgeService created and server started.");
    }

    private void createNotificationChannel() {
        NotificationChannel channel = new NotificationChannel(
                CHANNEL_ID,
                "Health Bridge Service",
                NotificationManager.IMPORTANCE_LOW
        );
        channel.setDescription("Background listener for syncing readings directly to Google Health");
        NotificationManager manager = getSystemService(NotificationManager.class);
        if (manager != null) {
            manager.createNotificationChannel(channel);
        }
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (server == null) {
            stopSelf(startId);
            return START_NOT_STICKY;
        }
        return START_STICKY;
    }

    @Override
    public void onDestroy() {
        if (server != null) {
            server.stop();
        }
        super.onDestroy();
        Log.i(TAG, "BridgeService destroyed.");
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }
}
