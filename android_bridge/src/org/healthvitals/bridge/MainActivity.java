package org.healthvitals.bridge;

import android.app.Activity;
import android.content.Intent;
import android.health.connect.HealthConnectManager;
import android.os.Bundle;
import android.widget.Button;
import android.widget.TextView;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.NetworkInterface;
import java.util.Enumeration;

public class MainActivity extends Activity {
    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setContentView(R.layout.activity_main);

        // Start BridgeService in background
        Intent serviceIntent = new Intent(this, BridgeService.class);
        startForegroundService(serviceIntent);

        TextView statusText = findViewById(R.id.statusText);
        TextView infoText = findViewById(R.id.infoText);
        Button permButton = findViewById(R.id.permButton);

        statusText.setText("Status: Bridge Active & Running");

        String ip = "127.0.0.1";
        try {
            for (Enumeration<NetworkInterface> en = NetworkInterface.getNetworkInterfaces(); en.hasMoreElements(); ) {
                NetworkInterface intf = en.nextElement();
                for (Enumeration<InetAddress> enumIpAddr = intf.getInetAddresses(); enumIpAddr.hasMoreElements(); ) {
                    InetAddress addr = enumIpAddr.nextElement();
                    if (!addr.isLoopbackAddress() && addr instanceof Inet4Address) {
                        ip = addr.getHostAddress();
                        break;
                    }
                }
            }
        } catch (Exception ignored) {}

        infoText.setText("Direct Google Health Bridge\n" +
                "Wi-Fi LAN: http://" + ip + ":8989/sync\n" +
                "USB (ADB forward): http://127.0.0.1:8989/sync\n" +
                "Bluetooth: SPP RFCOMM (GoogleHealthBridge)\n\n" +
                "No Health & Vitals Android app required.\n" +
                "All incoming readings write directly into Android Health Connect.");

        permButton.setOnClickListener(v -> {
            try {
                Intent intent = new Intent(HealthConnectManager.ACTION_MANAGE_HEALTH_PERMISSIONS);
                intent.putExtra(Intent.EXTRA_PACKAGE_NAME, getPackageName());
                startActivity(intent);
            } catch (Exception e) {
                try {
                    Intent fallback = new Intent("androidx.health.ACTION_HEALTH_CONNECT_SETTINGS");
                    startActivity(fallback);
                } catch (Exception ignored) {}
            }
        });
    }
}
