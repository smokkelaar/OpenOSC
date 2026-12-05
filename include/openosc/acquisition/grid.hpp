#pragma once
#include "openosc/acquisition/spectrum.hpp"

namespace openosc::scope {
enum class GridMetric : uint8_t { Amplitude, Frequency, Residual };

// Engineering monitor, not a calibrated PMU or an IEC 61000 flickermeter.
struct GridResult {
    static constexpr unsigned SpectrumBins = 256;
    static constexpr double MaximumFrequencyHz = 10.0;
    enum Flag : unsigned {
        Clipped = 1U << 0, Uncalibrated = 1U << 1, AcCoupled = 1U << 2,
        LowSignal = 1U << 3, ShortWindow = 1U << 4, TimingUnverified = 1U << 5,
        InvalidInput = 1U << 6, CarrierMissing = 1U << 7,
        BandwidthLimited = 1U << 8
    };
    bool valid = false;
    unsigned flags = 0;
    uint32_t sequence = 0;
    uint64_t timestampUs = 0;
    // binHz is FFT bin spacing; resolutionHz is Hann equivalent noise
    // bandwidth. Zero-padding does not improve the observing resolution.
    double durationSeconds = 0, sampleRateHz = 0, binHz = 0, resolutionHz = 0;
    // rmsVolts is the AC waveform RMS (record mean/DC removed), including
    // harmonics. voltsPerCode includes the captured probe ratio exactly once.
    double fundamentalHz = 0, rmsVolts = 0, voltsPerCode = 0;
    float clippedFraction = 0;
    // Metric order: amplitude modulation (%), frequency modulation (mHz),
    // additive residual voltage (V). bandRms integrates exactly 3 <= f <= 4 Hz.
    // peakAmplitude and spectrum ordinates are sine PEAK amplitudes, not RMS.
    float bandRms[3]{}, peakHz[3]{}, peakAmplitude[3]{}, noiseFloor[3]{};
};

class GridAnalyzer {
public:
    // Owns the entire scratch for this call and invalidates Spectrum's cached
    // window/mean. Display spectrum m is scratch.amplitude[m*SpectrumBins+i]
    // at frequency i*10/(SpectrumBins-1). No samples are joined across records.
    // timestampUs is copied from the capture; it is not an absolute UTC clock.
    // Uncalibrated/AC-coupled residual voltage is unavailable (NaN), while
    // amplitude/frequency modulation may still be inspected with their flags.
    static bool calculate(SpectrumStorage &scratch, const FrameView &frame,
                          Channel channel, GridResult &result);
};
} // namespace openosc::scope
