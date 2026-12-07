#include "openosc/decode/cp_history.hpp"
#include "openosc/acquisition/control_pilot.hpp"
#include "openosc/acquisition/sample_plan.hpp"
#include "openosc/decode/threshold.hpp"
#include "openosc/decode/table_text.hpp"
#include <cstring>
#include <initializer_list>
#include <cmath>
#include <vector>
#include <unity.h>

using namespace openosc::decoding;
using namespace openosc::decoding::protocols;

void setUp() {}
void tearDown() {}

namespace {
ResultSet decodeEdges(const std::vector<Transition> &edges, unsigned rate = 1000000, unsigned chunk = 3) {
    CpDecoder decoder;
    decoder.configure(openosc::Rational{rate, 1});
    ResultSet result;
    result.reset(RecordKey{}, 0, Protocol::ControlPilot);
    decoder.start(result, 0);
    for (unsigned i = 0; i < edges.size(); i += chunk)
        decoder.feed(edges.data() + i, unsigned(edges.size() - i) < chunk ? unsigned(edges.size() - i) : chunk, result);
    decoder.finish(edges.empty() ? 0 : edges.back().index + 1, result);
    return result;
}
std::vector<Transition> cycles(std::initializer_list<unsigned> highTimes, unsigned period = 1000) {
    std::vector<Transition> edges{{0, 1, 0}};
    unsigned at = 0;
    for (auto high : highTimes) {
        edges.push_back({at + high, 0, 0});
        at += period;
        edges.push_back({at, 1, 0});
    }
    return edges;
}
ResultSet decodeSamples(const std::vector<uint16_t> &words, unsigned rate, unsigned chunk, unsigned *glitches = nullptr) {
    using namespace openosc::scope;
    FrameMetadata metadata;
    metadata.layout = Layout::Linear;
    metadata.samples = metadata.ring = uint32_t(words.size());
    metadata.samplesPerSecond = {rate, 1};
    metadata.channels[0].enabled = true;
    const uint16_t *banks[] = {words.data(), nullptr, nullptr, nullptr};
    FrameView frame(metadata, banks, words.size());
    TEST_ASSERT_TRUE(frame.valid());
    ThresholdCodes codes;
    codes.high = 1; codes.low = -1; codes.status = ThresholdCodes::Status::Ok;
    ThresholdStream stream;
    stream.begin(codes, uint32_t(std::ceil(double(CpMinimumPulseNs) * rate / 1e9)), Channel(0));
    CpDecoder decoder;
    decoder.configure({rate, 1});
    ResultSet result;
    result.reset(RecordKey{}, 0, Protocol::ControlPilot);
    decoder.start(result, 0); // Partial first high/low levels must not become a whole cycle.
    Transition edges[ThresholdStream::Block + 1];
    for (unsigned i = 0; i < words.size(); i += chunk) {
        const unsigned n = unsigned(words.size() - i) < chunk ? unsigned(words.size() - i) : chunk;
        const unsigned found = stream.scan(frame, i, n, edges);
        decoder.feed(edges, found, result);
    }
    decoder.finish(unsigned(words.size()), result);
    if (glitches) *glitches = stream.glitches();
    return result;
}
std::vector<uint16_t> pwm(unsigned rate, unsigned count, unsigned phase = 0, unsigned duty = 266) {
    std::vector<uint16_t> words(count);
    // Exactly 1 kHz, integer phase in thousandths of a cycle; use non-suspect ADC codes.
    for (unsigned i = 0; i < count; ++i)
        words[i] = uint8_t(((uint64_t(i) * 1000000 / rate + phase) % 1000) < duty ? 60 : -60);
    return words;
}
} // namespace

void test_partial_record_and_chunk_boundaries_do_not_bias_266_percent() {
    for (unsigned phase : {0u, 70u, 265u, 266u, 700u, 999u}) {
        for (unsigned chunk : {1u, 31u, 128u}) {
            const auto result = decodeSamples(pwm(1000000, 5751, phase), 1000000, chunk);
            TEST_ASSERT_EQUAL_UINT16(266, result.cpDutyPermille);
            TEST_ASSERT_EQUAL_UINT32(1000000, result.cpFrequencyMilliHz);
        }
    }
}

void test_undersampling_cannot_publish_40_percent_for_266_percent_pwm() {
    // The old decoder sees two high samples per five and reports 40% at 1 kHz.
    const auto result = decodeSamples(pwm(5000, 1000), 5000, 128);
    TEST_ASSERT_EQUAL_UINT16(0, result.cpDutyPermille);
    TEST_ASSERT_EQUAL_UINT32(0, result.cpFrequencyMilliHz);
    TEST_ASSERT_EQUAL_UINT32(0, cpCurrentLimit(result.cpDutyPermille, result.cpFrequencyMilliHz));
}

void test_32k_sampling_still_measures_pwm_with_its_sample_quantization() {
    for (unsigned phase = 0; phase < 1000; phase += 31) {
        const auto result = decodeSamples(pwm(32000, 640, phase), 32000, 31);
        TEST_ASSERT_UINT16_WITHIN(32, 266, result.cpDutyPermille);
        TEST_ASSERT_EQUAL_UINT32(1000000, result.cpFrequencyMilliHz);
    }
}

void test_glitches_do_not_move_real_edges_or_hlc_duty() {
    for (unsigned duty : {50u, 266u, 970u}) {
        auto words = pwm(10000000, 50000, 17, duty);
        // 0.8 us positive/negative excursions far from actual edges, including
        // one crossing a 128-point processing boundary. Both are shorter than 2 us.
        for (unsigned i = 124; i < 132; ++i) words[i] = uint8_t(-60);
        for (unsigned i = 9600; i < 9608; ++i) words[i] = uint8_t(60);
        unsigned glitches = 0;
        const auto result = decodeSamples(words, 10000000, 128, &glitches);
        TEST_ASSERT_EQUAL_UINT16(duty, result.cpDutyPermille);
        TEST_ASSERT_EQUAL_UINT32(1000000, result.cpFrequencyMilliHz);
        TEST_ASSERT_GREATER_THAN(0, glitches);
    }
}

void test_bad_period_cannot_hide_inside_a_valid_average_frequency() {
    // Three 1 ms periods plus a 2 ms malformed interval: the old average was
    // 800 Hz and 41.2%, falsely passing the current-limit frequency check.
    auto edges = cycles({266, 266, 266});
    edges.push_back({4266, 0, 0}); edges.push_back({5000, 1, 0});
    const auto bad = decodeEdges(edges);
    TEST_ASSERT_EQUAL_UINT32(0, bad.cpFrequencyMilliHz);
    // Two newly clean cycles are enough to recover, without carrying the bad span.
    edges.push_back({5266, 0, 0}); edges.push_back({6000, 1, 0});
    edges.push_back({6266, 0, 0}); edges.push_back({7000, 1, 0});
    const auto recovered = decodeEdges(edges);
    TEST_ASSERT_EQUAL_UINT16(266, recovered.cpDutyPermille);
    TEST_ASSERT_EQUAL_UINT32(1000000, recovered.cpFrequencyMilliHz);
}

void test_actual_cp_falling_edge_ringing_does_not_double_frequency() {
    // CH2 seq57650 at 100 MS/s, 2026-12-05: this measured falling-edge
    // snippet contains a 30 ns excursion back above zero after the first fall.
    // Repeat its measured 100020-point period to provide enough complete cycles.
    const int8_t ringing[] = {2, 2, 2, 1, 2, 1, 1, 2, 2, 0, -1, 2, 1, 1, -1, 0, 0, -2, -2, 0, 0, -1, -1, -1, -2};
    std::vector<uint16_t> words(4 * 100020);
    for (unsigned i = 0; i < words.size(); ++i) {
        const unsigned phase = i % 100020;
        words[i] = uint8_t(phase < 26605 ? 15 : -33);
        if (phase >= 26591 && phase < 26591 + sizeof ringing)
            words[i] = uint8_t(ringing[phase - 26591]);
    }
    unsigned glitches = 0;
    const auto result = decodeSamples(words, 100000000, 128, &glitches);
    TEST_ASSERT_EQUAL_UINT16(266, result.cpDutyPermille); // 26.5997% rounds to 26.6%, not down to 26.5%.
    TEST_ASSERT_EQUAL_UINT32(999800, result.cpFrequencyMilliHz);
    TEST_ASSERT_EQUAL_UINT32(4, glitches);
}

void test_real_duty_changes_are_not_averaged_or_pinned_to_266_percent() {
    const auto transient = decodeEdges(cycles({266, 266, 420}));
    TEST_ASSERT_EQUAL_UINT32(0, transient.cpFrequencyMilliHz); // One changed pulse is not yet a stable limit.
    const auto changed = decodeEdges(cycles({266, 266, 420, 420}));
    TEST_ASSERT_EQUAL_UINT16(420, changed.cpDutyPermille);
    TEST_ASSERT_EQUAL_UINT32(1000000, changed.cpFrequencyMilliHz);
    const auto back = decodeEdges(cycles({420, 420, 266, 266}));
    TEST_ASSERT_EQUAL_UINT16(266, back.cpDutyPermille);
}

void test_one_complete_cycle_or_rf_edges_are_not_a_cp_current_limit() {
    TEST_ASSERT_EQUAL_UINT32(0, decodeEdges(cycles({266})).cpFrequencyMilliHz);
    TEST_ASSERT_EQUAL_UINT32(0, decodeEdges(cycles({3, 3, 3}, 10)).cpFrequencyMilliHz);
    TEST_ASSERT_EQUAL_UINT32(0, decodeEdges(cycles({266, 266}, 2000)).cpFrequencyMilliHz);
}

void test_voltage_levels_map_to_the_six_iec_states_only() {
    TEST_ASSERT_EQUAL(uint8_t(CpState::A), uint8_t(cpStateFromLevels(12000, 12000)));
    TEST_ASSERT_EQUAL(uint8_t(CpState::A), uint8_t(cpStateFromLevels(12000, -12000))); // PWM does not rename A.
    TEST_ASSERT_EQUAL(uint8_t(CpState::B), uint8_t(cpStateFromLevels(9000, -12000)));
    TEST_ASSERT_EQUAL(uint8_t(CpState::C), uint8_t(cpStateFromLevels(6000, -12000)));
    TEST_ASSERT_EQUAL(uint8_t(CpState::D), uint8_t(cpStateFromLevels(3000, -12000)));
    TEST_ASSERT_EQUAL(uint8_t(CpState::E), uint8_t(cpStateFromLevels(0, 0)));
    TEST_ASSERT_EQUAL(uint8_t(CpState::F), uint8_t(cpStateFromLevels(-12000, -12000)));
    TEST_ASSERT_EQUAL_STRING("A", cpStateName(CpState::A));
    TEST_ASSERT_EQUAL_STRING("C", cpStateName(CpState::C));
}

void test_state_windows_and_invalid_levels() {
    TEST_ASSERT_EQUAL(uint8_t(CpState::A), uint8_t(cpStateFromLevels(10500, -12000)));
    TEST_ASSERT_EQUAL(uint8_t(CpState::B), uint8_t(cpStateFromLevels(10499, -12000)));
    TEST_ASSERT_EQUAL(uint8_t(CpState::B), uint8_t(cpStateFromLevels(7500, -12000)));
    TEST_ASSERT_EQUAL(uint8_t(CpState::C), uint8_t(cpStateFromLevels(7499, -12000)));
    TEST_ASSERT_EQUAL(uint8_t(CpState::C), uint8_t(cpStateFromLevels(4500, -12000)));
    TEST_ASSERT_EQUAL(uint8_t(CpState::D), uint8_t(cpStateFromLevels(4499, -12000)));
    TEST_ASSERT_EQUAL(uint8_t(CpState::E), uint8_t(cpStateFromLevels(1499, 0)));
    TEST_ASSERT_EQUAL(uint8_t(CpState::Unknown), uint8_t(cpStateFromLevels(0, -12000)));
    TEST_ASSERT_EQUAL(uint8_t(CpState::Unknown), uint8_t(cpStateFromLevels(5000, 1000)));
}

void test_pwm_duty_is_kept_separate_from_the_iec_state() {
    CpDecoder decoder;
    TEST_ASSERT_TRUE(decoder.configure(openosc::Rational{1000000, 1}));
    ResultSet result;
    result.reset(RecordKey{}, 0, Protocol::ControlPilot);
    decoder.start(result, 0);
    const Transition edges[] = {{0, 1, 0}, {160, 0, 0}, {1000, 1, 0}, {1160, 0, 0}, {2000, 1, 0}};
    decoder.feed(edges, sizeof edges / sizeof *edges, result);
    decoder.finish(3000, result);
    TEST_ASSERT_EQUAL_UINT16(160u, result.cpDutyPermille); // 16.0%; maps to 9.6 A elsewhere.
    TEST_ASSERT_EQUAL_UINT32(1000000u, result.cpFrequencyMilliHz);
    TEST_ASSERT_EQUAL(uint8_t(CpState::C), uint8_t(cpStateFromLevels(6000, -12000)));
}

void test_history_debounces_and_keeps_only_ten_transitions() {
    CpHistory history;
    CpHistoryEntry sample;
    sample.state = CpState::A;
    TEST_ASSERT_FALSE(history.observe(sample)); // First capture: candidate only.
    sample.timestampUs = 1000;
    TEST_ASSERT_TRUE(history.observe(sample));
    TEST_ASSERT_EQUAL(1u, history.size());
    TEST_ASSERT_FALSE(history.observe(sample)); // Same state is not logged repeatedly.

    sample.state = CpState::B;
    sample.timestampUs = 2000;
    TEST_ASSERT_FALSE(history.observe(sample)); // A single noisy record is ignored.
    sample.state = CpState::A;
    TEST_ASSERT_FALSE(history.observe(sample)); // Candidate reverted before confirmation.
    sample.state = CpState::B;
    TEST_ASSERT_FALSE(history.observe(sample));
    sample.timestampUs = 3000;
    TEST_ASSERT_TRUE(history.observe(sample));
    TEST_ASSERT_EQUAL(2u, history.size());
    TEST_ASSERT_EQUAL_UINT64(3000u, history.at(1).timestampUs);

    const CpState states[] = {CpState::C, CpState::D, CpState::E, CpState::F, CpState::A, CpState::B,
                              CpState::C, CpState::D, CpState::E, CpState::F, CpState::A, CpState::B};
    uint64_t stamp = 4000;
    for (const auto state : states) {
        sample.state = state; sample.timestampUs = stamp;
        TEST_ASSERT_FALSE(history.observe(sample));
        sample.timestampUs += 1000;
        TEST_ASSERT_TRUE(history.observe(sample));
        stamp += 2000;
    }
    TEST_ASSERT_EQUAL(CpHistory::Capacity, history.size());
    const CpState lastTen[] = {CpState::E, CpState::F, CpState::A, CpState::B, CpState::C,
                               CpState::D, CpState::E, CpState::F, CpState::A, CpState::B};
    for (unsigned i = 0; i < CpHistory::Capacity; ++i)
        TEST_ASSERT_EQUAL(uint8_t(lastTen[i]), uint8_t(history.at(i).state));
}

void test_live_pwm_and_current_fit_the_screen_even_for_unknown_state() {
    Settings settings;
    settings.protocol = Protocol::ControlPilot;
    ResultSet result;
    result.reset(RecordKey{}, 0, Protocol::ControlPilot);
    result.status = DecodeStatus::Done;
    result.cpState = uint8_t(CpState::C);
    result.cpValid = true;
    result.cpHasPwm = true;
    result.cpFrequencyMilliHz = 1000000;
    TableText::Line text;
    for (const unsigned duty : {160u, 267u, 850u, 960u, 970u}) {
        result.cpDutyPermille = duty;
        result.cpCurrentMilliAmps = cpCurrentLimit(duty, result.cpFrequencyMilliHz);
        TableText::info(settings, &result, nullptr, {}, text);
        TEST_ASSERT_NOT_NULL(std::strstr(text, "PWM "));
        TEST_ASSERT_NOT_NULL(std::strstr(text, "A max/ph"));
        TEST_ASSERT_TRUE(std::strlen(text) <= TableText::InfoWidth);
    }
    result.cpDutyPermille = 160;
    result.cpCurrentMilliAmps = 9600;
    TableText::info(settings, &result, nullptr, {}, text);
    TEST_ASSERT_EQUAL_STRING("C PWM 16.0% 9.6A max/ph", text);
    result.cpValid = false;
    result.cpState = uint8_t(CpState::Unknown);
    TableText::info(settings, &result, nullptr, {}, text);
    TEST_ASSERT_EQUAL_STRING("UNK PWM 16.0% 9.6A max/ph", text);
    result.cpDutyPermille = 50;
    result.cpCurrentMilliAmps = 0;
    TableText::info(settings, &result, nullptr, {}, text);
    TEST_ASSERT_NOT_NULL(std::strstr(text, "HLC"));
    result.cpHasPwm = false;
    TableText::info(settings, &result, nullptr, {}, text);
    TEST_ASSERT_NOT_NULL(std::strstr(text, "no PWM"));
    result.cpHasPwm = true;
    result.cpFrequencyMilliHz = 0;
    TableText::info(settings, &result, nullptr, {}, text);
    TEST_ASSERT_NOT_NULL(std::strstr(text, "PWM --"));
    TEST_ASSERT_NOT_NULL(std::strstr(text, "faster/longer"));
    TEST_ASSERT_NULL(std::strstr(text, "%"));
}

void test_voltage_sampling_does_not_lock_to_pwm_phase() {
    // Synthetic 1 kHz at 32 kSa/s: fixed stride 32 saw only the high plateau
    // (or only low at a different trigger phase). Both must be measured.
    for (unsigned phase = 0; phase < 32; ++phase) {
        unsigned high = 0, low = 0;
        for (unsigned point = 0; point < 32768; ++point) {
            if (!cpSamplePoint(point)) continue;
            if ((point + phase) % 32 < 5) ++high; else ++low;
        }
        TEST_ASSERT_EQUAL_UINT32(1024, high + low);
        TEST_ASSERT_TRUE(high > 100 && high < 220);
        TEST_ASSERT_TRUE(low > 800);
    }
}

void test_current_limit_boundaries_and_invalid_frequency() {
    TEST_ASSERT_EQUAL_UINT32(0, cpCurrentLimit(50, 1000000));
    TEST_ASSERT_EQUAL_UINT32(0, cpCurrentLimit(79, 1000000));
    TEST_ASSERT_EQUAL_UINT32(6000, cpCurrentLimit(80, 1000000));
    TEST_ASSERT_EQUAL_UINT32(9600, cpCurrentLimit(160, 1000000));
    TEST_ASSERT_EQUAL_UINT32(51000, cpCurrentLimit(850, 1000000));
    TEST_ASSERT_EQUAL_UINT32(52750, cpCurrentLimit(851, 1000000));
    TEST_ASSERT_EQUAL_UINT32(80000, cpCurrentLimit(960, 1000000));
    TEST_ASSERT_EQUAL_UINT32(80000, cpCurrentLimit(970, 1000000));
    TEST_ASSERT_EQUAL_UINT32(0, cpCurrentLimit(971, 1000000));
    TEST_ASSERT_EQUAL_UINT32(0, cpCurrentLimit(160, 2000000));
}

void test_cp_setup_replaces_previous_acquisition() {
    using namespace openosc::scope;
    constexpr unsigned c = 0;
    openosc::ScopeRequest r;
    r.setChannel(1, true);
    r.setChannel(c, false);
    r.frontend.coupling[c] = Coupling::Ac;
    r.frontend.range[c] = 0;
    r.frontend.position[c] = 150;
    r.probeNumerator[c] = 10;
    r.trigger.mode = TriggerMode::Single;
    r.trigger.type = TriggerType::Width;
    r.timebaseNs = 500000000;
    r.recordPoints = RecordBudget::Maximum;
    configureControlPilot(r);
    TEST_ASSERT_TRUE(r.frontend.enabled[c] && !r.frontend.enabled[c ^ 1]);
    TEST_ASSERT_TRUE(r.frontend.coupling[c] == Coupling::Dc);
    TEST_ASSERT_EQUAL_UINT32(5000, VoltageRanges::millivolts(r.frontend.range[c]));
    TEST_ASSERT_EQUAL_INT(80, r.frontend.position[c]);
    TEST_ASSERT_EQUAL_UINT32(1, r.probeNumerator[c]);
    TEST_ASSERT_TRUE(r.trigger.channel == Channel(c) && r.trigger.mode == TriggerMode::Auto && !r.trigger.qualified());
    TEST_ASSERT_EQUAL_UINT32(500000, r.timebaseNs);
    TEST_ASSERT_EQUAL_UINT32(131072, r.depth());
    TEST_ASSERT_FALSE(r.rolling());
    SamplePlan plan;
    TEST_ASSERT_TRUE(SamplePlan::calculate(r.timebaseNs, r.depth(), 100000000, r.depth(), plan,
                                           SamplePlan::FullSpeedHeadroom * 2, 2, r.windowPoints()));
    TEST_ASSERT_TRUE(plan.rate.value() > 25e6 && double(plan.count) / plan.rate.value() >= 0.004);
    const auto fs = unsigned(plan.rate.value());
    const auto pwmResult = decodeSamples(pwm(fs, plan.count, 197), fs, 128);
    TEST_ASSERT_EQUAL_UINT16(266, pwmResult.cpDutyPermille);
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_cp_setup_replaces_previous_acquisition);
    RUN_TEST(test_voltage_levels_map_to_the_six_iec_states_only);
    RUN_TEST(test_state_windows_and_invalid_levels);
    RUN_TEST(test_pwm_duty_is_kept_separate_from_the_iec_state);
    RUN_TEST(test_partial_record_and_chunk_boundaries_do_not_bias_266_percent);
    RUN_TEST(test_undersampling_cannot_publish_40_percent_for_266_percent_pwm);
    RUN_TEST(test_32k_sampling_still_measures_pwm_with_its_sample_quantization);
    RUN_TEST(test_glitches_do_not_move_real_edges_or_hlc_duty);
    RUN_TEST(test_bad_period_cannot_hide_inside_a_valid_average_frequency);
    RUN_TEST(test_actual_cp_falling_edge_ringing_does_not_double_frequency);
    RUN_TEST(test_real_duty_changes_are_not_averaged_or_pinned_to_266_percent);
    RUN_TEST(test_one_complete_cycle_or_rf_edges_are_not_a_cp_current_limit);
    RUN_TEST(test_history_debounces_and_keeps_only_ten_transitions);
    RUN_TEST(test_live_pwm_and_current_fit_the_screen_even_for_unknown_state);
    RUN_TEST(test_voltage_sampling_does_not_lock_to_pwm_phase);
    RUN_TEST(test_current_limit_boundaries_and_invalid_frequency);
    return UNITY_END();
}
