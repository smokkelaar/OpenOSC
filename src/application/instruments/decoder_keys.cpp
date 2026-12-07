#include "openosc/application/controller.hpp"
#include "openosc/acquisition/control_pilot.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/platform/input.hpp"
#include "openosc/decode/protocols/cp.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

// The protocol decoder on the Scope (docs/SCOPE_PROTOCOL_DECODERS_PLAN.md §4.4): its settings
// panel, the keys of its own screens (Split, Decoder only) and what the view shows of the job.
namespace openosc {
namespace {
void cpTimeText(uint64_t timestampUs, char *out, size_t capacity) {
    const uint64_t totalMs = timestampUs / 1000u;
    const uint32_t seconds = uint32_t(totalMs / 1000u);
    const uint32_t hours = seconds / 3600u, minutes = (seconds / 60u) % 60u, secs = seconds % 60u;
    std::snprintf(out, capacity, "T+%02lu:%02lu:%02lu.%03lu", static_cast<unsigned long>(hours),
                  static_cast<unsigned long>(minutes), static_cast<unsigned long>(secs),
                  static_cast<unsigned long>(totalMs % 1000u));
}
void cpVoltageText(int32_t mv, char *out, size_t capacity) {
    const uint32_t absMv = uint32_t(mv < 0 ? -int64_t(mv) : mv);
    const uint32_t tenths = (absMv + 50u) / 100u;
    std::snprintf(out, capacity, "%c%lu.%luV", mv < 0 ? '-' : '+', static_cast<unsigned long>(tenths / 10u),
                  static_cast<unsigned long>(tenths % 10u));
}
void cpHistoryRow(const decoding::CpHistoryEntry &entry, char *out, size_t capacity) {
    char time[24], positive[16], negative[16];
    cpTimeText(entry.timestampUs, time, sizeof time);
    cpVoltageText(entry.positiveMv, positive, sizeof positive);
    cpVoltageText(entry.negativeMv, negative, sizeof negative);
    // History records voltage evidence; live PWM/current stay in the title above it.
    std::snprintf(out, capacity, "%s %s %s/%s", time,
                  decoding::protocols::cpStateName(entry.state), positive, negative);
}
void cpHistoryDetail(const decoding::CpHistoryEntry &entry, char (*out)[decoding::TableText::Capacity]) {
    for (unsigned i = 0; i < 5; ++i) out[i][0] = 0;
    const char *name = decoding::protocols::cpStateName(entry.state);
    const char *description = decoding::protocols::cpStateShortDescription(entry.state);
    char time[24], positive[16], negative[16];
    cpTimeText(entry.timestampUs, time, sizeof time);
    cpVoltageText(entry.positiveMv, positive, sizeof positive);
    cpVoltageText(entry.negativeMv, negative, sizeof negative);
    std::snprintf(out[0], decoding::TableText::Capacity, "State %s: %s", name, description);
    std::snprintf(out[1], decoding::TableText::Capacity, "Time: %s (since scope start)", time);
    std::snprintf(out[2], decoding::TableText::Capacity, "CP voltage levels: %s / %s", positive, negative);
    if (!entry.hasPwm) {
        std::snprintf(out[3], decoding::TableText::Capacity, "PWM --; no current limit measured");
        return;
    }
    if (entry.frequencyMilliHz < 800000 || entry.frequencyMilliHz > 1200000) {
        std::snprintf(out[3], decoding::TableText::Capacity, "PWM --; need clean complete cycles");
        std::snprintf(out[4], decoding::TableText::Capacity, "Use faster sampling / longer capture");
        return;
    }
    if (entry.dutyPermille >= 30 && entry.dutyPermille <= 70) {
        std::snprintf(out[3], decoding::TableText::Capacity, "PWM ~1kHz %u.%u%%: HLC (ISO 15118)",
                      entry.dutyPermille / 10u, entry.dutyPermille % 10u);
        return;
    }
    const uint32_t current = decoding::protocols::cpCurrentLimit(entry.dutyPermille, entry.frequencyMilliHz);
    if (!current) {
        std::snprintf(out[3], decoding::TableText::Capacity, "PWM ~1kHz, %u.%u%%; current range invalid",
                      entry.dutyPermille / 10u, entry.dutyPermille % 10u);
        return;
    }
    const uint32_t onePhaseDeciKw = (current * 230u + 50000u) / 100000u;
    const uint32_t threePhaseDeciKw = (current * 690u + 50000u) / 100000u;
    std::snprintf(out[3], decoding::TableText::Capacity, "PWM %u.%u%%; max %lu.%luA/phase",
                  entry.dutyPermille / 10u, entry.dutyPermille % 10u,
                  static_cast<unsigned long>(current / 1000u), static_cast<unsigned long>((current % 1000u) / 100u));
    std::snprintf(out[4], decoding::TableText::Capacity, "Est. ~%lu.%lukW 1ph / %lu.%lukW 3ph at 230V",
                  static_cast<unsigned long>(onePhaseDeciKw / 10u), static_cast<unsigned long>(onePhaseDeciKw % 10u),
                  static_cast<unsigned long>(threePhaseDeciKw / 10u), static_cast<unsigned long>(threePhaseDeciKw % 10u));
}
} // namespace
bool ApplicationController::decoderScreen() const {
    return uiReady_ && state_.mode == MeasurementMode::Oscilloscope && !state_.settingsOpen && panel_ == Panel::None &&
           prefs_.scope.decoder.enabled && prefs_.scope.decoder.view != decoding::View::Annotations;
}
// UART autobaud (plan §6.3), a hint only. MENU on Detect baud in HOLD: the held record is searched in
// the job's bounded slices (decoding waits). A confirmed rate (one clean rate, >= 3 correct characters,
// at most one bad per eight) is shown as "rate? MENU" and applied only by that next MENU, and only
// while the settings are those it was found with; anything else is said, never applied.
bool ApplicationController::baudHintReady() const {
    const auto &search = decoder_.baudSearch();
    return search.state == decoding::DecodeJob::BaudSearch::State::Done && search.hint.confirmed &&
           search.settingsHash == decoder_.settings().hash();
}
void ApplicationController::baudAction(uint32_t now) {
    const auto &search = decoder_.baudSearch();
    if (baudHintReady()) {
        auto settings = prefs_.scope.decoder;
        settings.uart.baud = search.hint.baud;
        const unsigned valid = search.hint.valid, invalid = search.hint.invalid;
        applyDecoder(settings, now); // A new hash: the hint is stale now (never applied twice).
        char text[128];
        const char *mode = decoding::Protocols::name(settings.protocol);
        i18n::format<TextId::DecodeBaudApplied>(text, sizeof text, mode, i18n::Integer(long(settings.uart.baud)), i18n::Integer(long(valid)),
                                                i18n::Integer(long(invalid)));
        view_.notify(Tooltip::Done, text, now);
        return;
    }
    if (decoder_.running()) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgDetectBaudDecoderBusy), now); return; }
    scope::FrameLease held;
    if (!data_.scopeHeld() || !data_.acquireScope(held)) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgDetectBaudNeedsHoldTheRecordTo), now); return; }
    if (!decoder_.searchBaud(held)) view_.notify(Tooltip::Unavailable, tr(TextId::MsgDetectBaudCheckTheSourceAndScale), now);
}
void ApplicationController::baudHintText(char *out, size_t capacity) const {
    using State = decoding::DecodeJob::BaudSearch::State;
    const auto &search = decoder_.baudSearch();
    switch (search.state) {
    case State::Running: i18n::format<TextId::DecodeMeasuringPercent>(out, capacity, i18n::Integer(long(decoder_.searchPercent()))); return;
    case State::Cancelled: i18n::copy(out, capacity, TextId::DecodeCancelled); return;
    case State::Done:
        if (baudHintReady()) { std::snprintf(out, capacity, "%lu? MENU", static_cast<unsigned long>(search.hint.baud)); return; }
        if (search.settingsHash == decoder_.settings().hash()) { i18n::copy(out, capacity, TextId::DecodeNoSureRate); return; }
        break;
    case State::Idle: break;
    }
    i18n::copy(out, capacity, data_.scopeHeld() ? TextId::DecodeMenuMeasure : TextId::DecodeHoldFirst);
}
// Save CSV's value: the published result it would save, else why there is none (its state's word).
void ApplicationController::decoderSummary() {
    const auto *shown = prefs_.scope.decoder.enabled ? decoder_.results().published() : nullptr;
    char text[48];
    i18n::copy(text, sizeof text, TextId::DecodeNoResult);
    if (shown && shown->status == decoding::DecodeStatus::Done)
        i18n::format<TextId::DecodeEventsRecord>(text, sizeof text, i18n::Integer(long(shown->count())), i18n::Integer(long(shown->key().sequence)));
    else if (shown) i18n::format<TextId::DecodeNoneStatus>(text, sizeof text, decoding::TableText::statusWord(shown->status, false));
    else if (prefs_.scope.decoder.enabled && decoder_.running()) i18n::copy(text, sizeof text, TextId::DecodeDecoding);
    decoderEditor_.result(text);
    baudHintText(text, sizeof text);
    decoderEditor_.baudHint(text);
}
void ApplicationController::openDecoder(unsigned row) {
    decoderEditor_ = ui::DecoderProperties(prefs_.scope.decoder);
    decoderSummary();
    openPanel(Panel::Decoder, decoderEditor_, row);
}
void ApplicationController::applyDecoder(const decoding::Settings &settings, uint32_t now) {
    if (!settings.valid() || settings == prefs_.scope.decoder) return;
    if (settings.enabled && !prefs_.scope.decoder.enabled) decoderRow_ = 0;
    prefs_.scope.decoder = settings;
    configureDecoder(); // Another protocol, source or threshold: the old result is gone.
    changed(now);
    dataRefresh_ = true;
}
bool ApplicationController::setupControlPilot(uint32_t now) {
    auto request = data_.scopeRequest();
    scope::configureControlPilot(request);
    const auto scale = data_.scopeChannelFor(request, 0);
    if (scale.calibrated) request.trigger.level = int16_t(std::clamp(std::lround(scale.zeroCode), -127L, 127L));
    const auto previous = data_.interleaveMode();
    if (!data_.selectInterleave(scope::InterleaveMode::On)) return false;
    if (!applyScope(request, now, ScopeApply::Resume)) {
        data_.selectInterleave(previous);
        return false;
    }
    selectedChannel_ = 0;
    if (prefs_.scope.interleave != unsigned(scope::InterleaveMode::On)) {
        prefs_.scope.interleave = unsigned(scope::InterleaveMode::On);
        changed(now);
    }
    return true;
}
// DECode: settings (GitHub #217), the same path as a committed field. An open decoder panel is rebuilt
// from the settings in force, on the same row where it still has it: a list or number edit in progress
// there is dropped (the host's change wins, as SYST:POW:TIM's over Settings).
bool ApplicationController::remoteDecoder(const decoding::Settings &settings, uint32_t now) {
    if (!settings.valid()) return false;
    if (settings.enabled && settings.protocol == decoding::Protocol::ControlPilot) {
        if (settings.channel != 0) return false;
        if ((!prefs_.scope.decoder.enabled || prefs_.scope.decoder.protocol != settings.protocol) && !setupControlPilot(now)) return false;
    }
    if (settings == prefs_.scope.decoder) return true;
    applyDecoder(settings, now);
    if (panel_ != Panel::Decoder) return true;
    const auto row = decoderEditor_.row(navigator_.row());
    decoderEditor_ = ui::DecoderProperties(prefs_.scope.decoder);
    decoderSummary();
    const unsigned index = decoderEditor_.index(row);
    navigator_.reset(index < decoderEditor_.count() ? index : 0);
    view_.properties(decoderEditor_, navigator_);
    return true;
}
// Out of line: its buffers stay out of panelKeys' frame (on the deepest run() chain, test_stack_budget).
__attribute__((noinline)) void ApplicationController::decoderPanelKeys(uint32_t keys, uint32_t now) {
    const auto editedRow = decoderEditor_.row(navigator_.row());
    const bool cpField = editedRow == ui::DecoderProperties::Row::Protocol;
    const bool confirmAgain = cpField && keys == Keypad::Menu && navigator_.mode() == ui::PropertyNavigator::Mode::Choice &&
        decoderEditor_.settings().enabled && decoderEditor_.settings().protocol == decoding::Protocol::ControlPilot;
    const auto key = fieldKeys(keys, decoderEditor_, now);
    if (key == FieldKey::Action) { // Save CSV: the result its value named. Detect baud: search, or apply.
        const auto row = decoderEditor_.row(navigator_.row());
        if (row == ui::DecoderProperties::Row::SaveCsv) saveDecoderCsv(now);
        if (row == ui::DecoderProperties::Row::DetectBaud) baudAction(now);
        decoderSummary();
        view_.properties(decoderEditor_, navigator_);
        return;
    }
    if (key != FieldKey::Committed && !confirmAgain) return;
    const auto &settings = decoderEditor_.settings();
    if (settings.enabled && settings.protocol == decoding::Protocol::ControlPilot && cpField) {
        if (!setupControlPilot(now)) {
            openDecoder(0);
            view_.notify(Tooltip::Unavailable, "CH1 setup failed. Select EV CP again.", now);
            return;
        }
        triggerFollow_.forget();
    }
    applyDecoder(settings, now);
    // The editor stays (its LIN ID cursor too) unless the settings in force differ from it.
    if (decoderEditor_.settings() != prefs_.scope.decoder) decoderEditor_ = ui::DecoderProperties(prefs_.scope.decoder);
    decoderSummary();
    view_.properties(decoderEditor_, navigator_);
}
// Plan §4.4. F1 Protocol and F2 View open the panel on their row; F3 Jump; F4 leaves the decoder (the
// job stops and lets its record go, the settings and the last view stay saved), or Detail; MENU opens
// the selected event's Detail and closes it again; Up/Down choose an event (Detail: scroll), Left/Right
// a page (Detail: the event before or after); HOLD as on the Scope.
// Out of line: its buffers stay out of panelKeys' frame (on the deepest run() chain, test_stack_budget).
__attribute__((noinline)) void ApplicationController::decoderKeys(uint32_t keys, uint32_t now) {
    if (holdKeys(keys, now)) return;
    const bool controlPilot = prefs_.scope.decoder.protocol == decoding::Protocol::ControlPilot;
    if (keys & Keypad::F1) { decoderDetail_ = false; openDecoder(ui::DecoderProperties(prefs_.scope.decoder).index(ui::DecoderProperties::Row::Protocol)); return; }
    if (keys & Keypad::F2) { decoderDetail_ = false; openDecoder(ui::DecoderProperties(prefs_.scope.decoder).index(ui::DecoderProperties::Row::View)); return; }
    if ((keys & Keypad::F3) && !controlPilot) { jumpToEvent(now); return; }
    if ((keys & Keypad::F3) && controlPilot) return; // CP history rows have no retained raw frame to jump into.
    if (decoderDetail_ && (keys & (Keypad::F4 | Keypad::Menu))) { decoderDetail_ = false; return; } // Back to the table only.
    if (keys & Keypad::F4) {
        auto settings = prefs_.scope.decoder;
        settings.enabled = 0;
        applyDecoder(settings, now);
        return;
    }
    const auto *shown = decoderResult();
    const unsigned count = controlPilot ? cpHistory_.size() : shown ? shown->count() : 0;
    const unsigned page = view_.decodeTable().rows();
    if (!count) return;
    unsigned row = decoderRow_ < count ? decoderRow_ : count - 1;
    if (keys & Keypad::Menu) { decoderDetail_ = true; decoderLine_ = 0; return; }
    if (decoderDetail_) {
        if (controlPilot) {
            if (keys & Keypad::Up) row = row ? row - 1 : 0;
            if (keys & Keypad::Down) row = row + 1 < count ? row + 1 : count - 1;
            if (keys & Keypad::Left) row = row > page ? row - page : 0;
            if (keys & Keypad::Right) row = row + page < count ? row + page : count - 1;
            decoderRow_ = uint16_t(row);
            return;
        }
        if (keys & Keypad::Up) decoderLine_ = uint16_t(decoderLine_ ? decoderLine_ - 1 : 0);
        if (keys & Keypad::Down) {
            decoding::TableText::Line line; // Scrolled while a page more is there.
            if (decoding::TableText::detail(*shown, row, prefs_.scope.decoder, decoderLine_ + page, line)) ++decoderLine_;
        }
        if (keys & (Keypad::Left | Keypad::Right)) {
            row = keys & Keypad::Left ? (row ? row - 1 : 0) : (row + 1 < count ? row + 1 : count - 1);
            decoderLine_ = 0;
        }
        decoderRow_ = uint16_t(row);
        return;
    }
    if (keys & Keypad::Up) row = row ? row - 1 : 0;
    if (keys & Keypad::Down) row = row + 1 < count ? row + 1 : count - 1;
    if (keys & Keypad::Left) row = row > page ? row - page : 0;
    if (keys & Keypad::Right) row = row + page < count ? row + page : count - 1;
    decoderRow_ = uint16_t(row);
}
// F3 Jump (plan §5.5): the trace at the selected event, only on the very record it was decoded from:
// held (HOLD) and with the result's full key. A new analog record is never taken for it: RAW UNAVAILABLE.
// Decoder only shows Split for it (the table stays).
void ApplicationController::jumpToEvent(uint32_t now) {
    const auto *shown = decoderResult();
    if (!shown || decoderRow_ >= shown->count()) return;
    scope::FrameLease held;
    if (!data_.scopeHeld() || !data_.acquireScope(held) || !decoder_.shows(held.view().metadata())) {
        view_.notify(Tooltip::Unavailable, tr(TextId::MsgRawUnavailableJumpNeedsTheDecodedRecord), now);
        return;
    }
    const auto &m = held.view().metadata();
    const auto &e = shown->event(decoderRow_);
    auto options = view_.waveform().options();
    // The window without pan, then the pan (ppb of the record) that centres the event in it.
    plot::Viewport base;
    auto zero = options; zero.panPpb = 0;
    const auto &shownViewport = view_.waveform().model().viewport();
    const unsigned width = shownViewport.width > 1 ? shownViewport.width : unsigned(plot::PlotFrame::PlotWidth);
    if (m.samples < 2 || !base.calculate(m, zero, width, shownViewport.height ? shownViewport.height : 1)) return;
    const int64_t centre = (int64_t(e.first) + int64_t(e.last)) * 32768; // Q16 of the middle point.
    const int64_t shift = centre - int64_t(base.spanQ16 / 2) - base.startQ16;
    const double pan = std::round(double(shift) * plot::Options::PanFull / (double(m.samples - 1) * 65536));
    held.release();
    if (prefs_.scope.decoder.view == decoding::View::Table) {
        auto settings = prefs_.scope.decoder;
        settings.view = decoding::View::Split;
        applyDecoder(settings, now);
    }
    beginHeldView(); // HOLD exploration: RUN brings the view back.
    options.panPpb = int32_t(std::clamp<double>(pan, -plot::Options::PanFull, plot::Options::PanFull));
    view_.waveform().configure(options);
    decoderDetail_ = false;
    dataRefresh_ = true;
}
void ApplicationController::syncHostRecord(uint32_t now) {
    auto &hosts = data_.frameHosts();
    decoder_.hostDemand(hosts.demanding(now));
    if (const auto *shared = decoder_.hostRecord())
        if (!hosts.owed(shared->metadata().sequence, decoder_.hostSharedAt(), now)) decoder_.dropHostRecord();
}
void ApplicationController::configureDecoder() {
    decoder_.configure(prefs_.scope.decoder);
    data_.attachBackground(prefs_.scope.decoder.enabled ? &decoder_ : nullptr);
}
// Plan §5.3, RUN Complete and HOLD under a drawn trace: the trace follows the job. A new record goes
// to the job first and is shown when its result is published (handOver), so the trace, its
// annotations and the table are one record; records that come while one is read are not shown
// (counted as skipped). A record decoded before (HOLD), or one the job does not take (a status
// at once), is shown as it is. Off: the newest record, as always.
bool ApplicationController::scopeFrame(scope::FrameLease &frame) {
    if (!prefs_.scope.decoder.enabled) return data_.acquireScope(frame);
    decoder_.keepForDisplay(true);
    if (decoder_.handOver(frame)) return true;
    if (decoder_.running()) { noteSkipped(); return false; }
    if (!data_.acquireScope(frame)) return false;
    return !decoder_.offer(frame); // Taken: shown when read through.
}
void ApplicationController::feedDecoder() {
    decoder_.keepForDisplay(false);
    if (decoder_.running()) { noteSkipped(); return; }
    scope::FrameLease frame;
    if (data_.acquireScope(frame)) decoder_.offer(frame);
}
void ApplicationController::noteSkipped() {
    scope::FrameLease newer;
    if (data_.acquireScope(newer, false)) decoder_.offer(newer); // Counted once per record, never taken.
}
// Under a trace only the result of the record it shows; without one the newest result.
const decoding::ResultSet *ApplicationController::decoderResult() const {
    if (!view_.traceDrawn()) return decoder_.results().published();
    const auto &model = view_.waveform().model();
    return model.hasFrame() ? decoder_.shows(model.metadata()) : nullptr;
}
void ApplicationController::showDecoder(uint32_t now) {
    const auto &settings = prefs_.scope.decoder;
    if (panel_ == Panel::Decoder && settings.enabled) { // The panel's live values (search progress, result).
        char hint[24];
        baudHintText(hint, sizeof hint);
        if (std::strcmp(hint, decoderEditor_.baudHint())) { decoderSummary(); view_.properties(decoderEditor_, navigator_); }
    }
    if (!settings.enabled) { // Off: the view is told once (F4, Protocol Off), then nothing a pass.
        if (view_.decoderShown()) view_.decoder(false, settings.view);
        decoderDetail_ = false;
        return;
    }
    view_.decoder(true, settings.view);
    const auto &results = decoder_.results();
    decoderRate_.update(results.revision(), results.published() != nullptr, now);
    const auto *shown = decoderResult();
    const bool controlPilot = settings.protocol == decoding::Protocol::ControlPilot;
    if (controlPilot) {
        const uint32_t settingsHash = settings.hash();
        if (cpHistorySettingsHash_ != settingsHash) {
            cpHistory_.reset();
            cpHistorySettingsHash_ = settingsHash;
            cpHistoryLastRecordValid_ = false;
            decoderRow_ = 0;
        }
        const auto *latest = results.published();
        if (latest && latest->status == decoding::DecodeStatus::Done && latest->settingsHash() == settingsHash) {
            const auto &key = latest->key();
            if (!cpHistoryLastRecordValid_ || key.generation != cpHistoryLastGeneration_ || key.sequence != cpHistoryLastSequence_ ||
                key.timestampUs != cpHistoryLastTimestampUs_) {
                const unsigned oldCount = cpHistory_.size();
                const bool followingLatest = !oldCount || decoderRow_ >= oldCount - 1;
                const auto oldRevision = cpHistory_.revision();
                decoding::CpHistoryEntry sample;
                sample.timestampUs = key.timestampUs;
                sample.positiveMv = int16_t(std::clamp<int32_t>(latest->cpTopMv, int32_t(-32768), int32_t(32767)));
                sample.negativeMv = int16_t(std::clamp<int32_t>(latest->cpBottomMv, int32_t(-32768), int32_t(32767)));
                sample.dutyPermille = latest->cpDutyPermille;
                sample.frequencyMilliHz = latest->cpFrequencyMilliHz;
                sample.hasPwm = latest->cpHasPwm;
                sample.state = latest->cpValid ? decoding::protocols::CpState(latest->cpState) : decoding::protocols::CpState::Unknown;
                cpHistory_.observe(sample); // Two adjacent captures must agree before it is logged.
                cpHistoryLastGeneration_ = key.generation; cpHistoryLastSequence_ = key.sequence;
                cpHistoryLastTimestampUs_ = key.timestampUs;
                cpHistoryLastRecordValid_ = true;
                if (cpHistory_.revision() != oldRevision) {
                    if (followingLatest) decoderRow_ = uint16_t(cpHistory_.size() - 1);
                    else if (oldCount == decoding::CpHistory::Capacity && decoderRow_) --decoderRow_;
                }
            }
        }
        for (unsigned i = 0; i < decoding::CpHistory::Capacity; ++i) {
            if (i < cpHistory_.size()) cpHistoryRow(cpHistory_.at(i), cpHistoryRows_[i], sizeof cpHistoryRows_[i]);
            else cpHistoryRows_[i][0] = 0;
        }
        if (cpHistory_.size()) cpHistoryDetail(cpHistory_.at(decoderRow_ < cpHistory_.size() ? decoderRow_ : cpHistory_.size() - 1), cpHistoryDetails_);
        else for (auto &line : cpHistoryDetails_) line[0] = 0;
    } else if (cpHistorySettingsHash_ || cpHistoryLastRecordValid_) {
        cpHistory_.reset(); cpHistorySettingsHash_ = 0; cpHistoryLastRecordValid_ = false;
    }
    const unsigned count = controlPilot ? cpHistory_.size() : shown ? shown->count() : 0;
    if (decoderRow_ >= count) decoderRow_ = uint16_t(count ? count - 1 : 0);
    if (!count) decoderDetail_ = false;
    decoding::TableText::Counters counters;
    counters.recordsPerSecondX10 = decoderRate_.perSecondX10();
    counters.age = decoderRate_.age(now, counters.ageMs);
    counters.skipped = decoder_.skipped();
    counters.exporting = decoder_.results().held(); // The decoder waits for an export (EXPORT).
    decoding::TableText::Line info;
    // The CP history is independent of the currently drawn trace. Use the latest
    // published record for live readings, even while browsing an older history row.
    const auto *infoResult = controlPilot ? results.published() : shown;
    if (controlPilot && infoResult && infoResult->settingsHash() != settings.hash()) infoResult = nullptr;
    decoding::TableText::info(decoder_.settings(), infoResult, decoder_.decoding(), counters, info);
    if (controlPilot) {
        const uint8_t state = infoResult && infoResult->status == decoding::DecodeStatus::Done && infoResult->cpValid
            ? infoResult->cpState : 0xFF;
        const bool changed = !cpDisplayInfoReady_ || state != cpDisplayState_;
        if (changed || uint32_t(now - cpDisplayAt_) >= 500) {
            std::snprintf(cpDisplayInfo_, sizeof cpDisplayInfo_, "%s", info);
            cpDisplayAt_ = now;
            cpDisplayState_ = state;
            cpDisplayInfoReady_ = true;
        }
        std::snprintf(info, sizeof info, "%s", cpDisplayInfo_);
    } else {
        cpDisplayInfoReady_ = false;
    }
    ui::DecodeTable::Content table;
    table.set = shown; table.sets = &results; table.revision = results.revision(); table.selected = decoderRow_;
    table.empty = controlPilot ? "Waiting for two matching CP captures" : tr(decoding::TableText::empty(shown, decoder_.running()));
    table.settings = &decoder_.settings(); table.detail = decoderDetail_; table.detailLine = decoderLine_;
    if (controlPilot) {
        table.history = cpHistoryRows_; table.historyDetail = cpHistoryDetails_;
        table.historyCount = cpHistory_.size(); table.historyDetailCount = 5; table.historyRevision = cpHistory_.revision();
    }
    view_.decoderResults(table, info, view_.traceDrawn() ? shown : nullptr);
}
} // namespace openosc
