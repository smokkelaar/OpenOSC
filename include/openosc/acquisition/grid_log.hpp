#pragma once
#include "openosc/acquisition/grid_tracking.hpp"
#include "openosc/data/decimal.hpp"
#include <cstring>

namespace openosc::scope {
// Testable bounded CSV formatter, also used by the native FatDataFile writer.
// Empty numeric fields mean unavailable, never zero volts or zero disturbance.
class GridCsvRow {
public:
    static constexpr unsigned Capacity = 768;
    static constexpr uint64_t ReserveBytes = 256U * 1024U;
    static constexpr const char *Columns =
        "elapsed_s,logged_elapsed_s,valid,flags,window_start_uptime_us,window_end_uptime_us,sequence,samples,sample_rate_hz,"
        "analysis_duration_s,resolution_hz,covered_s,coverage_pct,gaps,rms_v,fundamental_hz,volts_per_code,clipped_fraction,"
        "am_band_rms_pct,am_peak_hz,am_peak_pct,am_noise_pct,fm_band_rms_mhz,fm_peak_hz,fm_peak_mhz,fm_noise_mhz,"
        "residual_band_rms_v,residual_peak_hz,residual_peak_v,residual_noise_v\n";
    static bool canAppend(uint64_t bytes, size_t count) {
        return bytes <= ReserveBytes && count <= ReserveBytes - bytes;
    }
    bool encode(const GridResult &r, const GridTracking &tracking, uint64_t endUs, uint32_t samples,
                uint32_t seconds, uint64_t now, unsigned pendingFlags, GridHistoryEntry &entry) {
        used_ = 0; good_ = true;
        const uint64_t due = tracking.startUs + uint64_t(seconds) * 1000000;
        // A delayed loop cannot backfill a missed deadline with a later signal.
        const bool current = endUs && endUs + 5000000 >= due && endUs <= due + 3000000 && !tracking.stale(now);
        const bool valid = current && r.valid;
        const unsigned flags = r.flags | pendingFlags | (current ? 0U : GridTracking::Stale);
        integer(seconds); integer(tracking.elapsed(now)); integer(valid); integer(flags);
        integer(r.timestampUs); integer(endUs); integer(r.sequence); integer(samples);
        number(r.sampleRateHz); number(r.durationSeconds); number(r.resolutionHz);
        number(double(tracking.coveredUs) / 1000000); number(tracking.coverage(now)); integer(tracking.gaps);
        number(valid ? r.rmsVolts : NAN); number(valid ? r.fundamentalHz : NAN);
        number(r.voltsPerCode); number(r.clippedFraction);
        entry.elapsedSeconds = seconds; entry.valid = valid; entry.flags = flags;
        entry.rmsVolts = valid ? float(r.rmsVolts) : NAN;
        entry.fundamentalHz = valid ? float(r.fundamentalHz) : NAN;
        for (unsigned m = 0; m < 3; ++m) {
            entry.bandRms[m] = valid ? r.bandRms[m] : NAN;
            entry.peakHz[m] = valid ? r.peakHz[m] : NAN;
            number(entry.bandRms[m]); number(entry.peakHz[m]);
            number(valid ? r.peakAmplitude[m] : NAN); number(valid ? r.noiseFloor[m] : NAN);
        }
        if (used_ && good_) data_[used_ - 1] = '\n';
        return good_;
    }
    const char *data() const { return data_; }
    size_t size() const { return used_; }
private:
    void number(double value) {
        char text[32];
        if (!std::isfinite(value)) { field(""); return; }
        Decimal::number(value, text, sizeof text, 9); field(text);
    }
    void integer(uint64_t value) { char text[24]; Decimal::integer(value, text, sizeof text); field(text); }
    void field(const char *text) {
        const auto n = std::strlen(text);
        if (used_ + n + 1 >= sizeof data_) { good_ = false; return; }
        std::memcpy(data_ + used_, text, n); used_ += n; data_[used_++] = ','; data_[used_] = 0;
    }
    char data_[Capacity]{};
    size_t used_ = 0;
    bool good_ = true;
};
} // namespace openosc::scope
