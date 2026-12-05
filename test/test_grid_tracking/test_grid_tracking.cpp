#include "openosc/acquisition/grid_log.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <unity.h>

using namespace openosc::scope;
namespace {
FrameMetadata frame(uint64_t sessionStart, uint32_t endSeconds, uint32_t sequence) {
    FrameMetadata m;
    m.rolling = true; m.timingVerified = true; m.samplesPerSecond = {3200, 1};
    m.samples = m.ring = 64000; m.sequence = sequence; m.layout = Layout::Linear;
    m.timestampUs = sessionStart + uint64_t(endSeconds - 20) * 1000000;
    m.rollPhase = uint64_t(endSeconds - 20) * 3200;
    m.channels[0].enabled = true; m.channels[1].enabled = false;
    m.channels[0].calibrated = true; m.channels[0].voltsPerCode = 3.25;
    return m;
}
GridResult result(const FrameMetadata &m) {
    GridResult r;
    r.valid = true; r.timestampUs = m.timestampUs; r.sequence = m.sequence;
    r.durationSeconds = 19.96; r.resolutionHz = .075; r.sampleRateHz = 3200;
    r.rmsVolts = 230; r.fundamentalHz = 50; r.voltsPerCode = 3.25;
    for (unsigned i = 0; i < 3; ++i) { r.bandRms[i] = float(i + 1); r.peakHz[i] = 3.5f; r.peakAmplitude[i] = 4; }
    return r;
}
unsigned fields(const char *text) { return unsigned(std::count(text, text + std::strlen(text), ',')) + 1; }
}
void setUp() {}
void tearDown() {}
void test_hour_uses_unique_coverage_and_bounded_history_across_tick_and_sequence_wrap() {
    // Start just before the 32-bit millisecond clock wraps; sampling timestamps
    // remain 64-bit uptime, and frame sequences deliberately wrap during the run.
    constexpr uint64_t start = uint64_t(UINT32_MAX - 1000U) * 1000;
    GridTracking track; track.reset(start);
    GridHistory history;
    unsigned rows = 0; uint64_t csvBytes = 2048;
    for (uint32_t seconds = 20; seconds <= 3600; seconds += 2) {
        const auto m = frame(start, seconds, UINT32_MAX - 3U + seconds / 2);
        TEST_ASSERT_EQUAL_INT(int(GridTracking::Observation::New), int(track.observe(m, 0)));
        const uint64_t now = start + uint64_t(seconds) * 1000000;
        TEST_ASSERT_EQUAL_UINT32(seconds, track.elapsed(now));
        TEST_ASSERT_EQUAL_UINT64(uint64_t(seconds) * 1000000, track.coveredUs);
        if (track.due(seconds)) {
            GridCsvRow csv; GridHistoryEntry entry;
            TEST_ASSERT_TRUE(csv.encode(result(m), track, track.endUs, m.samples, seconds, now, 0, entry));
            TEST_ASSERT_TRUE(entry.valid);
            TEST_ASSERT_EQUAL_UINT(fields(GridCsvRow::Columns), fields(csv.data()));
            TEST_ASSERT_TRUE(GridCsvRow::canAppend(csvBytes, csv.size()));
            csvBytes += csv.size(); history.append(entry); track.rowWritten(); ++rows;
        }
    }
    TEST_ASSERT_EQUAL_UINT(180, rows);
    TEST_ASSERT_EQUAL_UINT(180, history.rows);
    TEST_ASSERT_EQUAL_UINT32(0, track.gaps);
    TEST_ASSERT_FLOAT_WITHIN(.0001, 100, track.coverage(start + 3600000000ULL));
    TEST_ASSERT_FALSE(track.due(4000));
    GridHistoryEntry first, last;
    TEST_ASSERT_TRUE(history.point(0, first)); TEST_ASSERT_EQUAL_UINT32(20, first.elapsedSeconds);
    TEST_ASSERT_TRUE(history.point(179, last)); TEST_ASSERT_EQUAL_UINT32(3600, last.elapsedSeconds);
    TEST_ASSERT_FALSE(history.point(180, last));
    TEST_ASSERT_EQUAL_UINT64(3600000000ULL, track.coveredUs);
}
void test_repeated_frozen_samples_cannot_make_new_rows_valid() {
    GridTracking track; track.reset(0); auto m = frame(0, 20, 7);
    TEST_ASSERT_EQUAL_INT(int(GridTracking::Observation::New), int(track.observe(m, 0)));
    TEST_ASSERT_EQUAL_INT(int(GridTracking::Observation::Duplicate), int(track.observe(m, 0)));
    auto otherSequence = m; ++otherSequence.sequence;
    TEST_ASSERT_EQUAL_INT(int(GridTracking::Observation::Duplicate), int(track.observe(otherSequence, 0)));
    TEST_ASSERT_TRUE(track.stale(26000000));
    GridCsvRow csv; GridHistoryEntry entry;
    TEST_ASSERT_TRUE(csv.encode(result(m), track, track.endUs, m.samples, 40, 40000000, 0, entry));
    TEST_ASSERT_FALSE(entry.valid); TEST_ASSERT_TRUE(entry.flags & GridTracking::Stale);
    TEST_ASSERT_TRUE(std::isnan(entry.rmsVolts)); TEST_ASSERT_TRUE(std::isnan(entry.bandRms[0]));
    TEST_ASSERT_EQUAL_UINT64(20000000, track.coveredUs);
    TEST_ASSERT_FLOAT_WITHIN(.001, 50, track.coverage(40000000));
}
void test_gap_and_rolling_restart_are_explicit() {
    GridTracking track; track.reset(0);
    TEST_ASSERT_EQUAL_INT(int(GridTracking::Observation::New), int(track.observe(frame(0, 20, 1), 0)));
    TEST_ASSERT_EQUAL_INT(int(GridTracking::Observation::New), int(track.observe(frame(0, 60, 2), 0)));
    TEST_ASSERT_EQUAL_UINT32(1, track.gaps); TEST_ASSERT_TRUE(track.lastFlags & GridTracking::Gap);
    TEST_ASSERT_EQUAL_UINT64(40000000, track.coveredUs);
    TEST_ASSERT_FLOAT_WITHIN(.001, 66.6667, track.coverage(60000000));
    auto restart = frame(0, 62, 3); restart.rollPhase = 0;
    TEST_ASSERT_EQUAL_INT(int(GridTracking::Observation::New), int(track.observe(restart, 0)));
    TEST_ASSERT_EQUAL_UINT32(2, track.gaps);
}
void test_warmup_partial_records_cover_actual_samples_only() {
    GridTracking track; track.reset(1000000);
    auto m = frame(1000000, 20, 1); m.samples = 6400;
    TEST_ASSERT_EQUAL_INT(int(GridTracking::Observation::New), int(track.observe(m, 0)));
    TEST_ASSERT_EQUAL_UINT64(2000000, track.coveredUs);
    m.samples = 12800; ++m.sequence;
    TEST_ASSERT_EQUAL_INT(int(GridTracking::Observation::New), int(track.observe(m, 0)));
    TEST_ASSERT_EQUAL_UINT64(4000000, track.coveredUs); TEST_ASSERT_EQUAL_UINT32(0, track.gaps);
}
void test_scale_probe_coupling_and_rate_changes_are_rejected() {
    const auto initial = frame(1000000, 20, 1);
    for (unsigned change = 0; change < 8; ++change) {
        GridTracking track; track.reset(1000000); track.observe(initial, 0);
        auto m = frame(1000000, 22, 2);
        switch (change) {
        case 0: ++m.channels[0].millivoltsPerDivision; break;
        case 1: ++m.channels[0].probeNumerator; break;
        case 2: ++m.channels[0].probeDenominator; break;
        case 3: m.channels[0].coupling = Coupling::Ac; break;
        case 4: ++m.channels[0].zeroCode; break;
        case 5: m.channels[0].voltsPerCode *= 1.01; break;
        case 6: ++m.samplesPerSecond.numerator; break;
        case 7: m.channels[0].calibrated = false; break;
        }
        TEST_ASSERT_EQUAL_INT(int(GridTracking::Observation::Changed), int(track.observe(m, 0)));
        TEST_ASSERT_EQUAL_UINT64(20000000, track.coveredUs);
    }
}
void test_delayed_deadline_does_not_backfill_future_measurements() {
    GridTracking track; track.reset(0); auto m = frame(0, 60, 4); track.observe(m, 0);
    GridCsvRow csv; GridHistoryEntry entry;
    TEST_ASSERT_TRUE(csv.encode(result(m), track, track.endUs, m.samples, 20, 60000000, 0, entry));
    TEST_ASSERT_FALSE(entry.valid);
    TEST_ASSERT_EQUAL_STRING_LEN("20,60,0,", csv.data(), 8);
    TEST_ASSERT_TRUE(csv.encode(result(m), track, track.endUs, m.samples, 60, 60000000, 0, entry));
    TEST_ASSERT_TRUE(entry.valid);
}
void test_hour_history_preserves_individual_values_and_gap_flags() {
    GridHistory history; GridHistoryEntry a;
    a.elapsedSeconds = 20; a.valid = true; a.bandRms[0] = 2; a.bandRms[1] = 4; a.bandRms[2] = NAN;
    a.peakHz[0] = 3.4f; a.peakHz[1] = 3.8f; a.rmsVolts = 230; a.fundamentalHz = 50; history.append(a);
    auto b = a; b.elapsedSeconds = 40; b.bandRms[0] = 1; b.bandRms[1] = 8; b.peakHz[1] = 3.7f; history.append(b);
    b.elapsedSeconds = 60; b.valid = false; b.flags = GridTracking::Stale; history.append(b);
    GridHistoryEntry out; TEST_ASSERT_TRUE(history.point(0, out));
    TEST_ASSERT_EQUAL_UINT32(20, out.elapsedSeconds);
    TEST_ASSERT_TRUE(out.valid); TEST_ASSERT_FLOAT_WITHIN(.001, 2, out.bandRms[0]);
    TEST_ASSERT_FLOAT_WITHIN(.001, 4, out.bandRms[1]); TEST_ASSERT_FLOAT_WITHIN(.001, 3.8, out.peakHz[1]);
    TEST_ASSERT_FLOAT_WITHIN(.001, 230, out.rmsVolts); TEST_ASSERT_FLOAT_WITHIN(.001, 50, out.fundamentalHz);
    TEST_ASSERT_TRUE(std::isnan(out.bandRms[2]));
    TEST_ASSERT_TRUE(history.point(1, out)); TEST_ASSERT_FLOAT_WITHIN(.001, 3.7, out.peakHz[1]);
    TEST_ASSERT_TRUE(history.point(2, out)); TEST_ASSERT_FALSE(out.valid);
    TEST_ASSERT_TRUE(out.flags & GridTracking::Stale); TEST_ASSERT_FALSE(out.flags & GridTracking::Gap);
    // The same array stays bounded even if a future caller appends too many rows.
    for (unsigned i = 3; i <= GridHistory::Capacity; ++i) { a.elapsedSeconds = (i + 1) * 20; history.append(a); }
    TEST_ASSERT_EQUAL_UINT(GridHistory::Capacity, history.rows);
    TEST_ASSERT_TRUE(history.point(0, out)); TEST_ASSERT_EQUAL_UINT32(40, out.elapsedSeconds);
    history.reset(); TEST_ASSERT_EQUAL_UINT(0, history.rows);
}
void test_log_has_bounded_capacity_and_no_overflow_at_full() {
    TEST_ASSERT_TRUE(GridCsvRow::canAppend(GridCsvRow::ReserveBytes - 5, 5));
    TEST_ASSERT_FALSE(GridCsvRow::canAppend(GridCsvRow::ReserveBytes - 5, 6));
    TEST_ASSERT_FALSE(GridCsvRow::canAppend(UINT64_MAX - 3, 10));
    TEST_ASSERT_TRUE(uint64_t(GridCsvRow::Capacity) * 180 + 2048 < GridCsvRow::ReserveBytes);
    GridTracking track; track.reset(0); auto m = frame(0, 20, UINT32_MAX); track.observe(m, 0);
    auto r = result(m); r.rmsVolts = 1e100; r.sampleRateHz = 1e100;
    for (unsigned metric = 0; metric < 3; ++metric) r.bandRms[metric] = r.peakAmplitude[metric] = r.noiseFloor[metric] = 1e30f;
    GridCsvRow csv; GridHistoryEntry entry;
    TEST_ASSERT_TRUE(csv.encode(r, track, track.endUs, m.samples, 20, 20000000, UINT32_MAX, entry));
    TEST_ASSERT_LESS_THAN_UINT(GridCsvRow::Capacity, csv.size());
    TEST_ASSERT_EQUAL_CHAR('\n', csv.data()[csv.size() - 1]);
}
void test_invalid_timing_and_missing_rolling_phase_are_rejected() {
    GridTracking track; track.reset(0);
    auto m = frame(0, 20, 1); m.rolling = false;
    TEST_ASSERT_EQUAL_INT(int(GridTracking::Observation::Invalid), int(track.observe(m, 0)));
    m.rolling = true; m.rollPhase = FrameMetadata::NoRollPhase;
    TEST_ASSERT_EQUAL_INT(int(GridTracking::Observation::Invalid), int(track.observe(m, 0)));
    m.rollPhase = 0; m.samplesPerSecond = {0, 1};
    TEST_ASSERT_EQUAL_INT(int(GridTracking::Observation::Invalid), int(track.observe(m, 0)));
    m.samplesPerSecond = {1, UINT32_MAX};
    TEST_ASSERT_EQUAL_INT(int(GridTracking::Observation::Invalid), int(track.observe(m, 0)));
    m.samplesPerSecond = {3200, 1}; m.timestampUs = UINT64_MAX - 1000;
    TEST_ASSERT_EQUAL_INT(int(GridTracking::Observation::Invalid), int(track.observe(m, 0)));
    TEST_ASSERT_EQUAL_UINT64(0, track.coveredUs);
}
int main() {
    UNITY_BEGIN();
    RUN_TEST(test_hour_uses_unique_coverage_and_bounded_history_across_tick_and_sequence_wrap);
    RUN_TEST(test_repeated_frozen_samples_cannot_make_new_rows_valid);
    RUN_TEST(test_gap_and_rolling_restart_are_explicit);
    RUN_TEST(test_warmup_partial_records_cover_actual_samples_only);
    RUN_TEST(test_scale_probe_coupling_and_rate_changes_are_rejected);
    RUN_TEST(test_delayed_deadline_does_not_backfill_future_measurements);
    RUN_TEST(test_hour_history_preserves_individual_values_and_gap_flags);
    RUN_TEST(test_log_has_bounded_capacity_and_no_overflow_at_full);
    RUN_TEST(test_invalid_timing_and_missing_rolling_phase_are_rejected);
    return UNITY_END();
}
