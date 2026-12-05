#include "openosc/scpi/capture_info.hpp"
#include <unity.h>
#include <cstring>

void setUp() {}
void tearDown() {}

void test_triggered_capture_reports_actual_depth_rate_and_uptime() {
    openosc::scope::FrameMetadata m;
    m.sequence = 42; m.timestampUs = 86400123456ULL;
    m.samples = 130816; m.samplesPerSecond = {100000000, 1};
    m.triggered = true; m.triggerIndex = 13081; m.timingVerified = true;
    char text[160];
    TEST_ASSERT_TRUE(openosc::scpi::CaptureInfo::format(m, text, sizeof text));
    TEST_ASSERT_EQUAL_STRING("1,42,86400123456,130816,100000000,1,1,0,13081,1", text);
    TEST_ASSERT_EQUAL_UINT64(86400123456ULL, m.timestampUs);
    TEST_ASSERT_TRUE(m.triggered); // Formatting is read-only.
}

void test_forced_capture_does_not_claim_a_real_trigger_or_verified_timing() {
    openosc::scope::FrameMetadata m;
    m.sequence = 7; m.timestampUs = 123;
    m.samples = 65536; m.samplesPerSecond = {200000000, 3};
    m.forced = true;
    char text[160];
    TEST_ASSERT_TRUE(openosc::scpi::CaptureInfo::format(m, text, sizeof text));
    TEST_ASSERT_EQUAL_STRING("1,7,123,65536,200000000,3,0,1,0,0", text);
}

void test_full_uint64_timestamp_and_truncation_are_not_silent() {
    openosc::scope::FrameMetadata m;
    m.timestampUs = UINT64_MAX; m.sequence = UINT32_MAX;
    char text[160];
    TEST_ASSERT_TRUE(openosc::scpi::CaptureInfo::format(m, text, sizeof text));
    TEST_ASSERT_NOT_NULL(std::strstr(text, "4294967295,18446744073709551615,"));
    const auto length = std::strlen(text);
    TEST_ASSERT_FALSE(openosc::scpi::CaptureInfo::format(m, text, length));
    TEST_ASSERT_EQUAL_STRING("", text);
    TEST_ASSERT_FALSE(openosc::scpi::CaptureInfo::format(m, nullptr, 0));
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_triggered_capture_reports_actual_depth_rate_and_uptime);
    RUN_TEST(test_forced_capture_does_not_claim_a_real_trigger_or_verified_timing);
    RUN_TEST(test_full_uint64_timestamp_and_truncation_are_not_silent);
    return UNITY_END();
}
