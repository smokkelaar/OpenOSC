#pragma once
#include "openosc/acquisition/frame.hpp"
#include "openosc/data/decimal.hpp"
#include <cstdio>

namespace openosc::scpi {
// WAV:CAP?: versioned metadata of the same leased record as WAV:FRAM?/WAV:DATA?.
// Integer rate numerator/denominator and the full 64-bit uptime avoid rounding away
// acquisition timing evidence. No hardware access or acquisition changes here.
struct CaptureInfo {
    static bool format(const scope::FrameMetadata &m, char *out, size_t capacity) {
        if (!out || !capacity) return false;
        char timestamp[21];
        if (!Decimal::integer(m.timestampUs, timestamp, sizeof timestamp)) { out[0] = 0; return false; }
        const int n = std::snprintf(out, capacity, "1,%lu,%s,%lu,%lu,%lu,%u,%u,%lu,%u",
            static_cast<unsigned long>(m.sequence), timestamp, static_cast<unsigned long>(m.samples),
            static_cast<unsigned long>(m.samplesPerSecond.numerator), static_cast<unsigned long>(m.samplesPerSecond.denominator),
            unsigned(m.triggered), unsigned(m.forced), static_cast<unsigned long>(m.triggerIndex), unsigned(m.timingVerified));
        if (n < 0 || size_t(n) >= capacity) { out[0] = 0; return false; }
        return true;
    }
};
} // namespace openosc::scpi
