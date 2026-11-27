package org.healthvitals.bridge;

import org.json.JSONArray;
import org.json.JSONObject;

import java.time.Clock;
import java.time.Duration;
import java.time.Instant;
import java.time.LocalDateTime;
import java.time.OffsetDateTime;
import java.time.ZoneId;
import java.util.ArrayList;
import java.util.List;

/**
 * Pure-Java request processor shared by TCP/HTTP and Bluetooth RFCOMM adapters.
 */
public class BridgeRequestProcessor {
    private static final double MMOL_TO_MGDL = 18.0182;

    private final HealthConnectStore store;
    private final int port;
    private final Clock clock;

    public BridgeRequestProcessor(HealthConnectStore store, int port) {
        this(store, port, Clock.systemUTC());
    }

    public BridgeRequestProcessor(HealthConnectStore store, int port, Clock clock) {
        this.store = store;
        this.port = port;
        this.clock = clock;
    }

    public String statusJson() {
        JSONObject res = new JSONObject();
        try {
            res.put("status", "ok");
            res.put("service", "Google Health Direct Bridge");
            res.put("port", port);
            res.put("health_connect_ready", store.isAvailable());
        } catch (Exception ignored) {}
        return res.toString();
    }

    public String glucoseJson() {
        JSONObject res = new JSONObject();
        if (!store.isAvailable()) {
            return errorJson("HealthConnectManager is not available on this device.");
        }
        try {
            Instant end = Instant.now(clock).plus(Duration.ofHours(1));
            Instant start = end.minus(Duration.ofDays(14));
            List<HealthConnectStore.GlucoseSample> records = store.readRecentGlucose(start, end, 50);
            JSONArray arr = new JSONArray();
            for (HealthConnectStore.GlucoseSample rec : records) {
                double mmol = rec.mmolPerLiter();
                JSONObject item = new JSONObject();
                item.put("mg_dl", Math.round(mmol * MMOL_TO_MGDL * 10.0) / 10.0);
                item.put("mmol_l", mmol);
                item.put("timestamp", rec.timestamp().toString());
                item.put("specimen_source", rec.specimenSource());
                item.put("relation_to_meal", rec.relationToMeal());
                item.put("meal_type", rec.mealType());
                arr.put(item);
            }
            res.put("success", true);
            res.put("count", arr.length());
            res.put("records", arr);
            return res.toString();
        } catch (Exception e) {
            return errorJson(e.getMessage());
        }
    }

    public String syncJson(String body) {
        if (!store.isAvailable()) {
            return errorJson("HealthConnectManager is not available on this device.");
        }
        try {
            String trimmed = body == null ? "" : body.trim();
            List<HealthConnectStore.BloodPressureInput> inputs = new ArrayList<>();
            if (trimmed.startsWith("[")) {
                JSONArray arr = new JSONArray(trimmed);
                for (int i = 0; i < arr.length(); i++) {
                    HealthConnectStore.BloodPressureInput parsed = parseReading(arr.getJSONObject(i));
                    if (parsed != null) {
                        inputs.add(parsed);
                    }
                }
            } else {
                HealthConnectStore.BloodPressureInput parsed = parseReading(new JSONObject(trimmed));
                if (parsed != null) {
                    inputs.add(parsed);
                }
            }
            if (inputs.isEmpty()) {
                return errorJson("No valid biometric readings parsed from JSON payload.");
            }
            int count = store.insertReadings(inputs);
            JSONObject res = new JSONObject();
            res.put("success", true);
            res.put("inserted_records", count);
            res.put("message", "Successfully inserted " + count + " record(s) into Google Health Connect.");
            return res.toString();
        } catch (Exception e) {
            return errorJson(e.getMessage());
        }
    }

    private HealthConnectStore.BloodPressureInput parseReading(JSONObject json) {
        double sys = json.optDouble("systolic", json.optDouble("val1", 0.0));
        double dia = json.optDouble("diastolic", json.optDouble("val2", 0.0));
        double pulse = json.optDouble("pulse", json.optDouble("heart_rate", json.optDouble("val3", 0.0)));
        if ((sys <= 0 || dia <= 0) && pulse <= 0) {
            return null;
        }
        Instant timestamp = parseTimestamp(json.optString("timestamp", ""));
        return new HealthConnectStore.BloodPressureInput(sys, dia, pulse, timestamp);
    }

    Instant parseTimestamp(String tsStr) {
        if (tsStr == null || tsStr.isBlank()) {
            return Instant.now(clock);
        }
        String trimmed = tsStr.trim();
        try {
            return Instant.parse(trimmed);
        } catch (Exception ignored) {}
        try {
            return OffsetDateTime.parse(trimmed).toInstant();
        } catch (Exception ignored) {}
        try {
            return LocalDateTime.parse(trimmed).atZone(ZoneId.systemDefault()).toInstant();
        } catch (Exception ignored) {}
        try {
            long epoch = Long.parseLong(trimmed);
            return epoch > 10_000_000_000L ? Instant.ofEpochMilli(epoch) : Instant.ofEpochSecond(epoch);
        } catch (Exception ignored) {}
        throw new IllegalArgumentException("Invalid timestamp format: " + tsStr);
    }

    private static String errorJson(String message) {
        JSONObject res = new JSONObject();
        try {
            res.put("success", false);
            res.put("error", message == null ? "Unknown error" : message);
        } catch (Exception ignored) {}
        return res.toString();
    }
}
