package org.healthvitals.bridge;

import java.time.Instant;
import java.util.List;

/**
 * Seam for Health Connect persistence so request processing can be tested without Android.
 */
public interface HealthConnectStore {
    record BloodPressureInput(double systolic, double diastolic, double pulse, Instant timestamp) {}

    record GlucoseSample(
            double mmolPerLiter,
            Instant timestamp,
            int specimenSource,
            int relationToMeal,
            int mealType
    ) {}

    boolean isAvailable();

    int insertReadings(List<BloodPressureInput> readings) throws Exception;

    List<GlucoseSample> readRecentGlucose(Instant start, Instant end, int pageSize) throws Exception;
}
