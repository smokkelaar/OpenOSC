#include "openosc/decode/cp_history.hpp"
#include "openosc/decode/threshold.hpp"
#include <unity.h>

using namespace openosc::decoding;
using namespace openosc::decoding::protocols;

void setUp() {}
void tearDown() {}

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

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_voltage_levels_map_to_the_six_iec_states_only);
    RUN_TEST(test_state_windows_and_invalid_levels);
    RUN_TEST(test_pwm_duty_is_kept_separate_from_the_iec_state);
    RUN_TEST(test_history_debounces_and_keeps_only_ten_transitions);
    return UNITY_END();
}
