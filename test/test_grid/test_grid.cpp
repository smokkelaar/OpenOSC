#include "openosc/acquisition/grid.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <unity.h>

using namespace openosc::scope;
namespace {
constexpr double Pi=3.14159265358979323846;
constexpr double Fs=3276.8;
static uint16_t samples[262144];
static SpectrumStorage scratch;
static GridResult result;
struct Signal {
    double seconds=20, carrier=50, codes=100, amPercent=0, fmHz=0, modulationHz=3.5;
    double additiveVolts=0, h3=0, h5=0, noiseCodes=0, drift=0;
    double offsetCodes=0;
    unsigned probeNumerator=1,probeDenominator=1;
    Channel channel=Channel::Ch1;
    bool calibrated=true, ac=false, timing=true;
};
bool run(Signal p={}) {
    FrameMetadata m;
    m.samples=m.ring=uint32_t(std::lround(p.seconds*Fs));
    m.layout=Layout::Linear; m.samplesPerSecond={16384,5};
    m.sequence=76; m.timestampUs=987654321; m.timingVerified=p.timing;
    const unsigned ch=unsigned(p.channel);
    m.channels[0].enabled=ch==0; m.channels[1].enabled=ch==1;
    m.channels[ch].calibrated=p.calibrated;
    m.channels[ch].voltsPerCode=std::sqrt(2.)*230/100;
    m.channels[ch].probeNumerator=p.probeNumerator;
    m.channels[ch].probeDenominator=p.probeDenominator;
    m.channels[ch].coupling=p.ac ? Coupling::Ac : Coupling::Dc;
    uint32_t seed=1234567;
    for(unsigned i=0;i<m.samples;++i) {
        const double t=i/Fs, phase=2*Pi*(p.carrier*t+.5*p.drift*t*t);
        const double mod=2*Pi*p.modulationHz*t;
        double x=p.codes*(1+p.amPercent/100*std::cos(mod))*
            std::cos(phase+(p.fmHz/p.modulationHz)*std::sin(mod));
        x+=p.additiveVolts/m.channels[ch].voltsPerCode*std::cos(mod)+p.offsetCodes;
        x+=p.h3*std::cos(3*phase+.3)+p.h5*std::cos(5*phase+.7);
        seed=1664525*seed+1013904223;
        x+=p.noiseCodes*(double(seed>>8)/double(1U<<24)-.5);
        const int code=std::clamp(int(std::lround(x)),-128,127);
        samples[i]=uint16_t(uint8_t(int8_t(code)))<<(8*ch);
    }
    const uint16_t *banks[4]={samples,nullptr,nullptr,nullptr};
    const FrameView frame(m,banks,m.samples);
    TEST_ASSERT_TRUE(frame.valid());
    const auto start=std::chrono::steady_clock::now();
    const bool ok=GridAnalyzer::calculate(scratch,frame,p.channel,result);
    const auto elapsed=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-start).count();
    std::printf("grid %gs: %lld us, f %.6f; peak %.4f/%.4f/%.4f Hz; amp %.4f/%.4f/%.4f; band %.4f/%.4f/%.4f; flags %u\n",
        p.seconds,static_cast<long long>(elapsed),result.fundamentalHz,result.peakHz[0],result.peakHz[1],result.peakHz[2],
        result.peakAmplitude[0],result.peakAmplitude[1],result.peakAmplitude[2],result.bandRms[0],result.bandRms[1],result.bandRms[2],result.flags);
    return ok;
}
}
void setUp() {}
void tearDown() {}

void test_pure_50_hz_quantized_has_no_false_3_5_hz() {
    TEST_ASSERT_TRUE(run());
    TEST_ASSERT_DOUBLE_WITHIN(.001,50,result.fundamentalHz);
    TEST_ASSERT_DOUBLE_WITHIN(.2,230,result.rmsVolts);
    TEST_ASSERT_TRUE(result.bandRms[0] < .03);
    TEST_ASSERT_TRUE(result.bandRms[1] < .5);
    TEST_ASSERT_TRUE(result.bandRms[2] < .05);
    TEST_ASSERT_EQUAL_UINT32(76,result.sequence);
    TEST_ASSERT_EQUAL_UINT64(987654321,result.timestampUs);
    TEST_ASSERT_EQUAL_UINT(0,result.flags);
}
void test_amplitude_modulation_3_5_hz() {
    Signal p; p.amPercent=2;
    TEST_ASSERT_TRUE(run(p));
    TEST_ASSERT_DOUBLE_WITHIN(.02,3.5,result.peakHz[0]);
    TEST_ASSERT_DOUBLE_WITHIN(.12,2,result.peakAmplitude[0]);
    TEST_ASSERT_DOUBLE_WITHIN(.08,2/std::sqrt(2.),result.bandRms[0]);
    TEST_ASSERT_TRUE(result.bandRms[1] < 1.);
}
void test_frequency_modulation_3_5_hz() {
    Signal p; p.fmHz=.03;
    TEST_ASSERT_TRUE(run(p));
    TEST_ASSERT_DOUBLE_WITHIN(.02,3.5,result.peakHz[1]);
    TEST_ASSERT_DOUBLE_WITHIN(2.,30,result.peakAmplitude[1]);
    TEST_ASSERT_DOUBLE_WITHIN(1.5,30/std::sqrt(2.),result.bandRms[1]);
    TEST_ASSERT_TRUE(result.bandRms[0] < .05);
}
void test_additive_low_frequency_voltage_is_not_amplitude_modulation() {
    Signal p; p.additiveVolts=2;
    TEST_ASSERT_TRUE(run(p));
    TEST_ASSERT_DOUBLE_WITHIN(.02,3.5,result.peakHz[2]);
    TEST_ASSERT_DOUBLE_WITHIN(.15,2,result.peakAmplitude[2]);
    TEST_ASSERT_DOUBLE_WITHIN(.1,2/std::sqrt(2.),result.bandRms[2]);
    TEST_ASSERT_TRUE(result.bandRms[0] < .05);
}
void test_frequency_drift_and_harmonics_do_not_make_3_5_hz() {
    Signal p; p.carrier=49.8; p.drift=.4/p.seconds; p.codes=85; p.h3=8; p.h5=4; p.noiseCodes=.5;
    TEST_ASSERT_TRUE(run(p));
    TEST_ASSERT_DOUBLE_WITHIN(.02,50,result.fundamentalHz);
    TEST_ASSERT_TRUE(result.bandRms[0] < .05);
    TEST_ASSERT_TRUE(result.bandRms[1] < 1.);
    TEST_ASSERT_TRUE(result.bandRms[2] < .1);
}
void test_clipping_is_explicit() {
    Signal p; p.codes=150;
    TEST_ASSERT_TRUE(run(p));
    TEST_ASSERT_TRUE(result.flags&GridResult::Clipped);
    TEST_ASSERT_TRUE(result.clippedFraction > .1);
}
void test_missing_carrier_and_low_signal_are_rejected() {
    Signal p; p.codes=0; p.additiveVolts=30;
    TEST_ASSERT_FALSE(run(p));
    TEST_ASSERT_TRUE(result.flags&GridResult::CarrierMissing);
    p.additiveVolts=0; p.noiseCodes=3;
    TEST_ASSERT_FALSE(run(p));
    TEST_ASSERT_TRUE(result.flags&GridResult::LowSignal);
    p.noiseCodes=0; p.codes=100; p.carrier=10;
    TEST_ASSERT_FALSE(run(p));
    TEST_ASSERT_TRUE(result.flags&GridResult::CarrierMissing);
    p.carrier=100;
    TEST_ASSERT_FALSE(run(p));
    TEST_ASSERT_TRUE(result.flags&GridResult::CarrierMissing);
}
void test_calibration_and_coupling_do_not_fabricate_voltage() {
    Signal p; p.calibrated=false; p.amPercent=2; p.timing=false;
    TEST_ASSERT_TRUE(run(p));
    TEST_ASSERT_TRUE(result.flags&GridResult::Uncalibrated);
    TEST_ASSERT_TRUE(result.flags&GridResult::TimingUnverified);
    TEST_ASSERT_TRUE(std::isnan(result.rmsVolts));
    TEST_ASSERT_TRUE(std::isnan(result.bandRms[2]));
    TEST_ASSERT_DOUBLE_WITHIN(.1,2/std::sqrt(2.),result.bandRms[0]);
    p.calibrated=true; p.ac=true;
    TEST_ASSERT_TRUE(run(p));
    TEST_ASSERT_TRUE(result.flags&GridResult::AcCoupled);
    TEST_ASSERT_TRUE(std::isnan(scratch.amplitude[2*GridResult::SpectrumBins+90]));
}
void test_short_window_and_zero_padding_resolution_are_honest() {
    Signal p; p.seconds=2;
    TEST_ASSERT_FALSE(run(p));
    TEST_ASSERT_TRUE(result.flags&GridResult::ShortWindow);
    p.seconds=10; p.amPercent=2;
    TEST_ASSERT_TRUE(run(p));
    TEST_ASSERT_TRUE(result.resolutionHz > .14);
    TEST_ASSERT_TRUE(result.binHz < .06);
    TEST_ASSERT_DOUBLE_WITHIN(.02,3.5,result.peakHz[0]);
}
void test_60_seconds_resolves_slow_iberian_mode() {
    Signal p; p.seconds=60; p.modulationHz=.2; p.amPercent=1;
    TEST_ASSERT_TRUE(run(p));
    TEST_ASSERT_DOUBLE_WITHIN(.005,.2,result.peakHz[0]);
    TEST_ASSERT_DOUBLE_WITHIN(.06,1,result.peakAmplitude[0]);
    TEST_ASSERT_DOUBLE_WITHIN(.002,.025,result.resolutionHz);
    TEST_ASSERT_TRUE(result.bandRms[0] < .02);
}
void test_off_bin_mixed_modulation_remains_separate() {
    Signal p; p.carrier=49.85; p.amPercent=1; p.fmHz=.03; p.additiveVolts=2;
    p.modulationHz=3.37; p.codes=90; p.h3=4; p.noiseCodes=.5;
    TEST_ASSERT_TRUE(run(p));
    for (unsigned m=0;m<3;++m) TEST_ASSERT_DOUBLE_WITHIN(.02,3.37,result.peakHz[m]);
    TEST_ASSERT_DOUBLE_WITHIN(.1,1,result.peakAmplitude[0]);
    TEST_ASSERT_DOUBLE_WITHIN(3,30,result.peakAmplitude[1]);
    TEST_ASSERT_DOUBLE_WITHIN(.2,2,result.peakAmplitude[2]);
}
void test_0_63_hz_frequency_oscillation() {
    Signal p; p.seconds=60; p.modulationHz=.63; p.fmHz=.05;
    TEST_ASSERT_TRUE(run(p));
    TEST_ASSERT_DOUBLE_WITHIN(.005,.63,result.peakHz[1]);
    TEST_ASSERT_DOUBLE_WITHIN(2,50,result.peakAmplitude[1]);
    TEST_ASSERT_TRUE(result.bandRms[1] < 1);
}
void test_channel_two_probe_scaling_and_dc_offset() {
    Signal p; p.channel=Channel::Ch2; p.probeNumerator=10; p.probeDenominator=2; p.offsetCodes=10;
    TEST_ASSERT_TRUE(run(p));
    TEST_ASSERT_DOUBLE_WITHIN(1,1150,result.rmsVolts);
    TEST_ASSERT_DOUBLE_WITHIN(.001,5*std::sqrt(2.)*230/100,result.voltsPerCode);
    TEST_ASSERT_TRUE(result.bandRms[2] < .25);
}
int main() {
    UNITY_BEGIN();
    RUN_TEST(test_pure_50_hz_quantized_has_no_false_3_5_hz);
    RUN_TEST(test_amplitude_modulation_3_5_hz);
    RUN_TEST(test_frequency_modulation_3_5_hz);
    RUN_TEST(test_additive_low_frequency_voltage_is_not_amplitude_modulation);
    RUN_TEST(test_frequency_drift_and_harmonics_do_not_make_3_5_hz);
    RUN_TEST(test_clipping_is_explicit);
    RUN_TEST(test_missing_carrier_and_low_signal_are_rejected);
    RUN_TEST(test_calibration_and_coupling_do_not_fabricate_voltage);
    RUN_TEST(test_short_window_and_zero_padding_resolution_are_honest);
    RUN_TEST(test_60_seconds_resolves_slow_iberian_mode);
    RUN_TEST(test_off_bin_mixed_modulation_remains_separate);
    RUN_TEST(test_0_63_hz_frequency_oscillation);
    RUN_TEST(test_channel_two_probe_scaling_and_dc_offset);
    return UNITY_END();
}
