#pragma once
#include "openosc/decode/protocols/types.hpp"

namespace openosc::decoding::protocols {
// IEC 61851-1 states are determined by the positive CP voltage level. PWM is a separate signal
// property; suffixes such as "B2" must not be presented as distinct IEC states.
enum class CpState : uint8_t { Unknown, A, B, C, D, E, F };
CpState cpStateFromLevels(int32_t positiveMv, int32_t negativeMv);
const char *cpStateName(CpState state);
const char *cpStateLabel(CpState state);
const char *cpStateShortDescription(CpState state);
const char *cpStateDescription(CpState state);

// One sample per 32-point block, with a varying phase. Fixed stride aliases PWM
// when its period is a multiple of 32 points and can miss an entire plateau.
inline bool cpSamplePoint(uint32_t point) {
    return (point & 31u) == (((point >> 5) * 2654435761u) >> 27);
}
uint32_t cpCurrentLimit(uint16_t dutyPermille, uint32_t frequencyMilliHz);
constexpr uint32_t CpMinimumPulseNs = 2000; // Ignore sub-2 us RF/ringing; even 3% CP lasts at least 25 us.

// Measures the positive CP PWM from zero-crossing transitions. Voltage plateaus are sampled by
// DecodeJob from the same raw record so the state is derived from both analog level and PWM.
class CpDecoder final : public ProtocolDecoder {
public:
    bool configure(const Rational &samplesPerSecond) { fs_ = samplesPerSecond.valid() ? samplesPerSecond.value() : 0; return fs_ > 0; }
    void start(ResultSet &result, int initialLevel) override;
    void feed(const Transition *transitions, unsigned count, ResultSet &result) override;
    void finish(uint32_t samples, ResultSet &result) override;
private:
    void clearPeriods();
    void period(uint32_t points, uint32_t high);
    double fs_ = 0;
    uint64_t periodPoints_ = 0, highPoints_ = 0;
    uint32_t cycles_ = 0;
    uint32_t previousRise_ = 0, previousFall_ = 0;
    uint32_t lastPeriod_ = 0, lastHigh_ = 0;
    bool haveRise_ = false, haveFall_ = false;
};
} // namespace openosc::decoding::protocols
