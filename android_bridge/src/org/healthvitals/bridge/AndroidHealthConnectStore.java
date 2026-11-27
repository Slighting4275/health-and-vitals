package org.healthvitals.bridge;

import android.content.Context;
import android.health.connect.HealthConnectException;
import android.health.connect.HealthConnectManager;
import android.health.connect.InsertRecordsResponse;
import android.health.connect.ReadRecordsRequestUsingFilters;
import android.health.connect.ReadRecordsResponse;
import android.health.connect.TimeInstantRangeFilter;
import android.health.connect.datatypes.BloodGlucoseRecord;
import android.health.connect.datatypes.BloodPressureRecord;
import android.health.connect.datatypes.HeartRateRecord;
import android.health.connect.datatypes.Metadata;
import android.health.connect.datatypes.Record;
import android.health.connect.datatypes.units.Pressure;
import android.os.OutcomeReceiver;

import java.time.Instant;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.Executor;
import java.util.concurrent.TimeUnit;

/**
 * Production HealthConnectStore adapter backed by Android HealthConnectManager with bounded timeouts.
 */
public class AndroidHealthConnectStore implements HealthConnectStore {
    private static final long TIMEOUT_SECONDS = 10L;

    private final HealthConnectManager manager;
    private final Executor executor;

    public AndroidHealthConnectStore(Context context, Executor executor) {
        this.manager = context.getSystemService(HealthConnectManager.class);
        this.executor = executor;
    }

    @Override
    public boolean isAvailable() {
        return manager != null;
    }

    @Override
    public int insertReadings(List<BloodPressureInput> readings) throws Exception {
        if (manager == null) {
            throw new IllegalStateException("HealthConnectManager is not available on this device.");
        }
        List<Record> records = new ArrayList<>();
        for (BloodPressureInput input : readings) {
            Instant ts = input.timestamp();
            if (input.systolic() > 0 && input.diastolic() > 0) {
                Metadata bpMeta = new Metadata.Builder()
                        .setClientRecordId("healthvitals_" + ts.toEpochMilli())
                        .build();
                records.add(new BloodPressureRecord.Builder(
                        bpMeta,
                        ts,
                        BloodPressureRecord.BodyPosition.BODY_POSITION_SITTING_DOWN,
                        Pressure.fromMillimetersOfMercury(input.systolic()),
                        Pressure.fromMillimetersOfMercury(input.diastolic()),
                        BloodPressureRecord.BloodPressureMeasurementLocation.BLOOD_PRESSURE_MEASUREMENT_LOCATION_LEFT_UPPER_ARM
                ).build());
            }
            if (input.pulse() > 0) {
                Metadata hrMeta = new Metadata.Builder()
                        .setClientRecordId("healthvitals_hr_" + ts.toEpochMilli())
                        .build();
                List<HeartRateRecord.HeartRateSample> samples = List.of(
                        new HeartRateRecord.HeartRateSample((long) input.pulse(), ts)
                );
                records.add(new HeartRateRecord.Builder(
                        hrMeta,
                        ts,
                        ts.plusSeconds(1),
                        samples
                ).build());
            }
        }
        if (records.isEmpty()) {
            return 0;
        }
        CompletableFuture<Integer> future = new CompletableFuture<>();
        manager.insertRecords(records, executor, new OutcomeReceiver<InsertRecordsResponse, HealthConnectException>() {
            @Override
            public void onResult(InsertRecordsResponse result) {
                future.complete(result.getRecords().size());
            }

            @Override
            public void onError(HealthConnectException error) {
                future.completeExceptionally(error);
            }
        });
        return future.get(TIMEOUT_SECONDS, TimeUnit.SECONDS);
    }

    @Override
    public List<GlucoseSample> readRecentGlucose(Instant start, Instant end, int pageSize) throws Exception {
        if (manager == null) {
            throw new IllegalStateException("HealthConnectManager is not available on this device.");
        }
        TimeInstantRangeFilter filter = new TimeInstantRangeFilter.Builder()
                .setStartTime(start)
                .setEndTime(end)
                .build();
        ReadRecordsRequestUsingFilters<BloodGlucoseRecord> request =
                new ReadRecordsRequestUsingFilters.Builder<>(BloodGlucoseRecord.class)
                        .setTimeRangeFilter(filter)
                        .setAscending(false)
                        .setPageSize(pageSize)
                        .build();

        CompletableFuture<List<BloodGlucoseRecord>> future = new CompletableFuture<>();
        manager.readRecords(request, executor, new OutcomeReceiver<ReadRecordsResponse<BloodGlucoseRecord>, HealthConnectException>() {
            @Override
            public void onResult(ReadRecordsResponse<BloodGlucoseRecord> result) {
                future.complete(result.getRecords());
            }

            @Override
            public void onError(HealthConnectException error) {
                future.completeExceptionally(error);
            }
        });

        List<BloodGlucoseRecord> raw = future.get(TIMEOUT_SECONDS, TimeUnit.SECONDS);
        List<GlucoseSample> out = new ArrayList<>(raw.size());
        for (BloodGlucoseRecord rec : raw) {
            out.add(new GlucoseSample(
                    rec.getLevel().getInMillimolesPerLiter(),
                    rec.getTime(),
                    rec.getSpecimenSource(),
                    rec.getRelationToMeal(),
                    rec.getMealType()
            ));
        }
        return out;
    }
}
