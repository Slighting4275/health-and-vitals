package org.healthvitals.bridge;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.util.Log;

public class BootReceiver extends BroadcastReceiver {
    private static final String TAG = "BootReceiver";

    @Override
    public void onReceive(Context context, Intent intent) {
        try {
            Intent serviceIntent = new Intent(context, BridgeService.class);
            context.startForegroundService(serviceIntent);
        } catch (Exception e) {
            Log.w(TAG, "Could not start BridgeService on boot: " + e.getMessage());
        }
    }
}
