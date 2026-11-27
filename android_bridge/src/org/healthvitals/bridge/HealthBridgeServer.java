package org.healthvitals.bridge;

import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothManager;
import android.bluetooth.BluetoothServerSocket;
import android.bluetooth.BluetoothSocket;
import android.content.Context;
import android.util.Log;

import java.io.BufferedInputStream;
import java.io.BufferedReader;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.net.InetSocketAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.util.UUID;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * Thin TCP/HTTP and Bluetooth RFCOMM transport server delegating requests to BridgeRequestProcessor.
 */
public class HealthBridgeServer {
    private static final String TAG = "HealthBridgeServer";
    public static final int HTTP_PORT = 8989;
    public static final UUID BT_UUID = UUID.fromString("00001101-0000-1000-8000-00805F9B34FB");

    private final Context context;
    private final ExecutorService executor = Executors.newCachedThreadPool();
    private final BridgeRequestProcessor processor;

    private ServerSocket tcpServerSocket;
    private BluetoothServerSocket btServerSocket;
    private volatile boolean isRunning = false;

    public HealthBridgeServer(Context context) {
        this.context = context;
        HealthConnectStore store = new AndroidHealthConnectStore(context, executor);
        this.processor = new BridgeRequestProcessor(store, HTTP_PORT);
    }

    public synchronized void start() {
        if (isRunning) return;
        isRunning = true;
        executor.execute(this::runTcpServer);
        executor.execute(this::runBluetoothServer);
        Log.i(TAG, "Google Health Direct Bridge servers started.");
    }

    public synchronized void stop() {
        isRunning = false;
        try {
            if (tcpServerSocket != null) tcpServerSocket.close();
        } catch (Exception ignored) {}
        try {
            if (btServerSocket != null) btServerSocket.close();
        } catch (Exception ignored) {}
        Log.i(TAG, "Google Health Direct Bridge servers stopped.");
    }

    private void runTcpServer() {
        try {
            tcpServerSocket = new ServerSocket();
            tcpServerSocket.setReuseAddress(true);
            tcpServerSocket.bind(new InetSocketAddress(HTTP_PORT));
            Log.i(TAG, "TCP Server listening on port " + HTTP_PORT);
            while (isRunning) {
                Socket client = tcpServerSocket.accept();
                executor.execute(() -> handleTcpClient(client));
            }
        } catch (Exception e) {
            if (isRunning) {
                Log.e(TAG, "TCP server error: " + e.getMessage());
            }
        }
    }

    private static String readHttpLine(InputStream in) throws Exception {
        ByteArrayOutputStream buf = new ByteArrayOutputStream();
        int b;
        while ((b = in.read()) != -1) {
            if (b == '\n') {
                break;
            }
            if (b != '\r') {
                buf.write(b);
            }
        }
        if (b == -1 && buf.size() == 0) {
            return null;
        }
        return buf.toString(StandardCharsets.UTF_8);
    }

    private static byte[] readExactBytes(InputStream in, int length) throws Exception {
        byte[] data = new byte[Math.max(0, length)];
        int offset = 0;
        while (offset < data.length) {
            int n = in.read(data, offset, data.length - offset);
            if (n < 0) break;
            offset += n;
        }
        if (offset == data.length) {
            return data;
        }
        byte[] truncated = new byte[offset];
        System.arraycopy(data, 0, truncated, 0, offset);
        return truncated;
    }

    private void handleTcpClient(Socket socket) {
        try (socket;
             InputStream in = new BufferedInputStream(socket.getInputStream());
             OutputStream out = socket.getOutputStream()) {

            String reqLine = readHttpLine(in);
            if (reqLine == null) return;

            String[] parts = reqLine.split(" ");
            String method = parts.length > 0 ? parts[0] : "GET";
            String path = parts.length > 1 ? parts[1] : "/";

            int contentLength = 0;
            String line;
            while ((line = readHttpLine(in)) != null && !line.isEmpty()) {
                if (line.toLowerCase().startsWith("content-length:")) {
                    try {
                        contentLength = Integer.parseInt(line.substring(15).trim());
                    } catch (Exception ignoredEx) {}
                }
            }

            if ("GET".equalsIgnoreCase(method)) {
                if ("/glucose".equals(path) || path.startsWith("/glucose?")) {
                    sendHttpResponse(out, 200, processor.glucoseJson());
                    return;
                }
                sendHttpResponse(out, 200, processor.statusJson());
                return;
            }

            if ("POST".equalsIgnoreCase(method)) {
                byte[] bodyBytes = readExactBytes(in, contentLength);
                String body = new String(bodyBytes, StandardCharsets.UTF_8);
                sendHttpResponse(out, 200, processor.syncJson(body));
                return;
            }

            sendHttpResponse(out, 404, "{\"error\": \"Not Found\"}");
        } catch (Exception e) {
            Log.e(TAG, "Error handling TCP client: " + e.getMessage(), e);
        }
    }

    private void sendHttpResponse(OutputStream out, int status, String jsonBody) {
        try {
            byte[] bytes = jsonBody.getBytes(StandardCharsets.UTF_8);
            String reason = status == 200 ? "OK" : "Not Found";
            String header = "HTTP/1.1 " + status + " " + reason + "\r\n" +
                    "Content-Type: application/json; charset=utf-8\r\n" +
                    "Access-Control-Allow-Origin: *\r\n" +
                    "Content-Length: " + bytes.length + "\r\n" +
                    "Connection: close\r\n\r\n";
            out.write(header.getBytes(StandardCharsets.UTF_8));
            out.write(bytes);
            out.flush();
        } catch (Exception ignored) {}
    }

    private void runBluetoothServer() {
        BluetoothManager bm = context.getSystemService(BluetoothManager.class);
        BluetoothAdapter adapter = bm != null ? bm.getAdapter() : null;
        if (adapter == null || !adapter.isEnabled()) {
            Log.w(TAG, "Bluetooth not available or disabled.");
            return;
        }
        try {
            btServerSocket = adapter.listenUsingRfcommWithServiceRecord("GoogleHealthBridge", BT_UUID);
            Log.i(TAG, "Bluetooth RFCOMM server listening with UUID " + BT_UUID);
            while (isRunning) {
                BluetoothSocket client = btServerSocket.accept();
                executor.execute(() -> handleBluetoothClient(client));
            }
        } catch (SecurityException se) {
            Log.w(TAG, "Missing BLUETOOTH_CONNECT permission: " + se.getMessage());
        } catch (Exception e) {
            if (isRunning) {
                Log.e(TAG, "Bluetooth server error: " + e.getMessage());
            }
        }
    }

    private void handleBluetoothClient(BluetoothSocket socket) {
        try (socket;
             InputStream in = socket.getInputStream();
             OutputStream out = socket.getOutputStream()) {
            BufferedReader reader = new BufferedReader(new InputStreamReader(in, StandardCharsets.UTF_8));
            String line;
            StringBuilder sb = new StringBuilder();
            while ((line = reader.readLine()) != null) {
                sb.append(line);
                if (line.endsWith("}")) break;
            }
            String resp = processor.syncJson(sb.toString());
            out.write((resp + "\n").getBytes(StandardCharsets.UTF_8));
            out.flush();
        } catch (Exception e) {
            Log.e(TAG, "Error handling Bluetooth client: " + e.getMessage());
        }
    }
}
