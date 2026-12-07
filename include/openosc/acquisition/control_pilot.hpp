#pragma once
#include "openosc/acquisition/request.hpp"

namespace openosc::scope {
// Direct BNC connection to the control pilot. A fixed bipolar range covers both
// the static pilot and PWM, including a transition from +12 V to -12 V.
inline void configureControlPilot(ScopeRequest &request) {
    constexpr unsigned channel = 0;
    request.setChannel(channel, true);
    request.setChannel(channel ^ 1, false);
    request.frontend.interleave = request.frontend.rangeBoost = false;
#ifdef OPENOSC_INTERLEAVE_PROBE
    request.frontend.sharedInput = false;
#endif
    VoltageRanges::index(5000, request.frontend.range[channel]);
    request.frontend.coupling[channel] = Coupling::Dc;
    request.frontend.position[channel] = 80;
    request.probeNumerator[channel] = request.probeDenominator[channel] = 1;
    // Keep five nominal 1 kHz cycles on screen for duty and state classification.
    request.timebaseNs = 500000;
    request.recordPoints = 131072;
    request.longerRecord = false;
    request.rollAuto = false;
    request.trigger = {};
    request.trigger.channel = Channel(channel);
    request.trigger.reject = true;
}
}
