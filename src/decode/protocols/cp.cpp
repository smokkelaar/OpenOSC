#include "openosc/decode/protocols/cp.hpp"

namespace openosc::decoding::protocols {
uint32_t cpCurrentLimit(uint16_t duty, uint32_t frequencyMilliHz) {
    if (frequencyMilliHz < 800000 || frequencyMilliHz > 1200000) return 0;
    if (duty >= 80 && duty < 100) return 6000;
    if (duty >= 100 && duty <= 850) return uint32_t(duty) * 60u;
    if (duty > 850 && duty <= 960) return uint32_t(duty - 640u) * 250u;
    if (duty > 960 && duty <= 970) return 80000;
    return 0;
}
CpState cpStateFromLevels(int32_t positiveMv, int32_t negativeMv) {
    // Broad IEC voltage windows, centered on the nominal +12/+9/+6/+3/0/-12 V levels.
    // A-D also require plausible DC plateaus or a negative PWM plateau; PWM never renames the state.
    const bool pwm = negativeMv <= -6000;
    const int64_t difference = int64_t(positiveMv) - negativeMv;
    const bool dc = negativeMv >= -1500 && difference >= -1500 && difference <= 1500;
    if (positiveMv >= 10500 && positiveMv <= 13500 && (pwm || dc)) return CpState::A;
    if (positiveMv >= 7500 && positiveMv < 10500 && (pwm || dc)) return CpState::B;
    if (positiveMv >= 4500 && positiveMv < 7500 && (pwm || dc)) return CpState::C;
    if (positiveMv >= 1500 && positiveMv < 4500 && (pwm || dc)) return CpState::D;
    if (positiveMv >= -1500 && positiveMv < 1500 && negativeMv >= -1500) return CpState::E;
    if (positiveMv <= -6000 && negativeMv <= -6000) return CpState::F;
    return CpState::Unknown;
}
const char *cpStateName(CpState s) {
    static constexpr const char *names[] = {"UNK", "A", "B", "C", "D", "E", "F"};
    return unsigned(s) < sizeof names / sizeof *names ? names[unsigned(s)] : "--";
}
const char *cpStateDescription(CpState s) {
    switch (s) {
    case CpState::A: return "EV not connected; CP positive level about +12 V.";
    case CpState::B: return "EV connected, not ready; CP positive level about +9 V.";
    case CpState::C: return "EV ready to charge; ventilation not required; about +6 V.";
    case CpState::D: return "EV ready to charge; ventilation required; about +3 V.";
    case CpState::E: return "CP near 0 V: error, short circuit, or supply fault.";
    case CpState::F: return "CP negative: EVSE unavailable or fault state.";
    default: return "CP level outside IEC 61851 state windows.";
    }
}
const char *cpStateLabel(CpState s) {
    switch (s) {
    case CpState::A: return "A NO EV";
    case CpState::B: return "B EV NOT READY";
    case CpState::C: return "C READY, NO VENT";
    case CpState::D: return "D READY, VENT REQ";
    case CpState::E: return "E FAULT";
    case CpState::F: return "F UNAVAILABLE";
    default: return "CP INVALID";
    }
}
const char *cpStateShortDescription(CpState s) {
    switch (s) {
    case CpState::A: return "EV not connected; ~12 V";
    case CpState::B: return "EV connected; not ready; ~9 V";
    case CpState::C: return "EV ready; no ventilation; ~6 V";
    case CpState::D: return "EV ready; vent required (~3 V)";
    case CpState::E: return "Error / short / 0 V";
    case CpState::F: return "EVSE unavailable";
    default: return "Outside state ranges";
    }
}
void CpDecoder::clearPeriods() {
    periodPoints_ = highPoints_ = 0; cycles_ = 0;
    lastPeriod_ = lastHigh_ = 0;
}
void CpDecoder::start(ResultSet &set, int initialLevel) {
    clearPeriods();
    set.cpDutyPermille = 0; set.cpFrequencyMilliHz = 0;
    haveRise_ = haveFall_ = false;
    previousRise_ = previousFall_ = 0;
    (void)initialLevel;
}
void CpDecoder::period(uint32_t points, uint32_t high) {
    // Validate each whole period, not only the average frequency. A missed cycle
    // or a ringing edge must not become an inflated current limit. At <32 points
    // per period, an aliased 26.6% waveform can appear as 40% even at the right Hz.
    if (points < 32 || !high || high >= points ||
        double(points) * 1200 < fs_ || double(points) * 800 > fs_) {
        clearPeriods();
        return;
    }
    if (lastPeriod_) {
        const uint64_t a = uint64_t(high) * lastPeriod_, b = uint64_t(lastHigh_) * points;
        const uint32_t shorter = points < lastPeriod_ ? points : lastPeriod_;
        const uint32_t quantization = (2000u + shorter - 1) / shorter;
        const uint32_t tolerance = quantization > 10 ? quantization : 10; // Two samples or 1 percentage point.
        if ((a > b ? a - b : b - a) * 1000 > uint64_t(tolerance) * points * lastPeriod_)
            clearPeriods();
    }
    // Only the latest agreeing run in this record. A real duty change is accepted
    // after two new complete cycles; never average the old and new current limits.
    lastPeriod_ = points; lastHigh_ = high;
    periodPoints_ += points; highPoints_ += high; ++cycles_;
}
void CpDecoder::feed(const Transition *transitions, unsigned count, ResultSet &) {
    for (unsigned i = 0; i < count; ++i) {
        const auto &t = transitions[i];
        if (t.level) {
            if (haveRise_) {
                if (t.index > previousRise_ && haveFall_ && previousFall_ > previousRise_ && previousFall_ < t.index)
                    period(t.index - previousRise_, previousFall_ - previousRise_);
                else clearPeriods();
            }
            previousRise_ = t.index;
            haveRise_ = true;
            haveFall_ = false;
        } else if (haveRise_) {
            previousFall_ = t.index;
            haveFall_ = true;
        }
    }
}
void CpDecoder::finish(uint32_t, ResultSet &set) {
    if (!periodPoints_ || !fs_ || cycles_ < 2) return;
    // Accumulated cycle count is represented by total periods; derive duty from their summed widths.
    set.cpDutyPermille = uint16_t((highPoints_ * 1000 + periodPoints_ / 2) / periodPoints_);
    const double frequency = fs_ * 1000.0 * cycles_ / double(periodPoints_);
    set.cpFrequencyMilliHz = frequency >= 4294967295.0 ? 0xFFFFFFFFu : uint32_t(frequency + 0.5);
}
} // namespace openosc::decoding::protocols
