#pragma once
#include "openosc/acquisition/grid.hpp"
#include <cmath>

namespace openosc::scope {
// Acquisition quality is separate from DSP quality. A repeated display frame is
// never another observation. Coverage is the union of actual sample intervals,
// not the number of overlapping 20-second analyses.
class GridTracking {
public:
    static constexpr uint32_t SessionSeconds = 3600, RowSeconds = 20;
    enum Flag : unsigned { Gap = 1U << 16, Stale = 1U << 17, InputChanged = 1U << 18 };
    enum class Observation { New, Duplicate, Invalid, Changed };
    void reset(uint64_t start) { *this = GridTracking{}; startUs = start; }
    Observation observe(const FrameMetadata &m, unsigned channel) {
        if (channel > 1 || !m.rolling || !m.hasRollPhase() || !m.samples ||
            !m.samplesPerSecond.valid() || !m.channels[channel].enabled) return Observation::Invalid;
        const auto &c = m.channels[channel];
        if (seen_ && (rate_.numerator != m.samplesPerSecond.numerator || rate_.denominator != m.samplesPerSecond.denominator ||
            scale_.millivoltsPerDivision != c.millivoltsPerDivision || scale_.probeNumerator != c.probeNumerator ||
            scale_.probeDenominator != c.probeDenominator || scale_.voltsPerCode != c.voltsPerCode || scale_.zeroCode != c.zeroCode ||
            scale_.coupling != c.coupling || scale_.analogPosition != c.analogPosition || scale_.calibrated != c.calibrated ||
            scale_.calibrationCrc != c.calibrationCrc)) return Observation::Changed;
        // Same integer time conversion as RollingBuffer::snapshot(). Guard
        // impossible metadata before multiplying, so corrupt rates cannot wrap.
        const uint64_t ticks = uint64_t(m.samples) * m.samplesPerSecond.denominator;
        if (ticks > UINT64_MAX / 1000000) return Observation::Invalid;
        const uint64_t span = ticks * 1000000 / m.samplesPerSecond.numerator;
        if (span > UINT64_MAX - m.timestampUs) return Observation::Invalid;
        const uint64_t end = m.timestampUs + span;
        if (end < m.timestampUs || end <= startUs) return Observation::Invalid;
        if (seen_ && (m.sequence == sequence_ || end <= endUs)) return Observation::Duplicate;
        const uint64_t tolerance = uint64_t(2000000.0 / m.samplesPerSecond.value()) + 3;
        bool gap = false;
        if (seen_) {
            gap = m.timestampUs > endUs + tolerance || m.timestampUs < timestamp_ || m.rollPhase < phase_;
            if (!gap && m.timestampUs > timestamp_) {
                const double expected = double(m.rollPhase - phase_) * 1000000.0 / m.samplesPerSecond.value();
                gap = std::fabs(expected - double(m.timestampUs - timestamp_)) > double(tolerance);
            }
        }
        if (gap) ++gaps;
        // A restart whose new interval overlaps the previous one still cannot
        // add duplicate time; any genuinely missing interval remains uncovered.
        const uint64_t lower = m.timestampUs > startUs ? m.timestampUs : startUs;
        const uint64_t from = seen_ && endUs > lower ? endUs : lower;
        if (end > from) coveredUs += end - from;
        seen_ = true; rate_ = m.samplesPerSecond; scale_ = c;
        sequence_ = m.sequence; timestamp_ = m.timestampUs; phase_ = m.rollPhase; endUs = end;
        lastFlags = gap ? unsigned(Gap) : 0U;
        return Observation::New;
    }
    uint32_t elapsed(uint64_t now) const { return now >= startUs ? uint32_t((now - startUs) / 1000000) : 0; }
    bool stale(uint64_t now) const { return !seen_ || (now > endUs && now - endUs > 5000000); }
    float coverage(uint64_t now) const {
        if (now <= startUs) return 0;
        const double percent = 100.0 * double(coveredUs) / double(now - startUs);
        return float(percent > 100 ? 100 : percent);
    }
    bool due(uint32_t seconds) const { return seconds >= nextRowSeconds && nextRowSeconds <= SessionSeconds; }
    void rowWritten() { nextRowSeconds += RowSeconds; }
    uint64_t startUs = 0, endUs = 0, coveredUs = 0;
    uint32_t gaps = 0, nextRowSeconds = RowSeconds;
    unsigned lastFlags = 0;
private:
    ChannelMetadata scale_;
    Rational rate_;
    uint64_t timestamp_ = 0, phase_ = 0;
    uint32_t sequence_ = 0;
    bool seen_ = false;
};

struct GridHistoryEntry {
    uint32_t elapsedSeconds = 0;
    float bandRms[3]{}, peakHz[3]{};
    float rmsVolts = 0, fundamentalHz = 0;
    unsigned flags = 0;
    bool valid = false;
};
// One hour of complete 20-second rows. Trend and history read the same bounded
// array: no duplicate day aggregation, and every on-screen point keeps details.
struct GridHistory {
    static constexpr unsigned Capacity = GridTracking::SessionSeconds / GridTracking::RowSeconds;
    GridHistoryEntry recent[Capacity]{};
    unsigned rows = 0, next = 0;
    void reset() {
        // Avoid a temporary history array on the firmware stack.
        for (auto &entry : recent) entry = GridHistoryEntry{};
        rows = next = 0;
    }
    void append(const GridHistoryEntry &entry) {
        recent[next] = entry;
        next = (next + 1) % Capacity;
        if (rows < Capacity) ++rows;
    }
    bool point(unsigned i, GridHistoryEntry &entry) const {
        if (i >= rows) return false;
        entry = recent[(next + Capacity - rows + i) % Capacity];
        return true;
    }
};
static_assert(sizeof(GridHistory) <= 8000, "Bounded NET histories must leave UI heap headroom");
} // namespace openosc::scope
