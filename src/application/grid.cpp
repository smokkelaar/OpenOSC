// Standalone NET scanner: temporary capture preset, overlapping live analyses,
// bounded on-screen history and a continuously synchronized one-hour CSV.
#include "openosc/application/controller.hpp"
#include "openosc/acquisition/grid_log.hpp"
#include "openosc/data/decimal.hpp"
#include "openosc/data/fat_file.hpp"
#include "openosc/platform/input.hpp"
#include "openosc/storage/layout.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <new>

namespace openosc {
struct GridSession {
    explicit GridSession(Filesystem &fs) : file(fs) {}
    ScopeRequest original, preset;
    scope::InterleaveMode interleave = scope::InterleaveMode::Off;
    scope::GridTracking tracking;
    scope::GridHistory history;
    scope::GridResult result;
    float spectra[3 * scope::GridResult::SpectrumBins]{};
    FatDataFile file;
    ui::GridViewData view;
    uint64_t resultEndUs = 0, bytes = 0;
    uint32_t analysisAt = 0, syncAt = 0, displayAt = 0, restoreAt = 0, stoppedSeconds = 0;
    uint32_t samples = 0;
    unsigned pendingFlags = 0;
    bool running = false, restoring = false, saving = false, logging = false, finishing = false, closing = false, held = false;
    const char *stopReason = "Stopped";
    char status[96] = "F1 starts 1h; use an isolated, rated mains probe";
    char logStatus[112] = "Selected input/range/probe retained; 20-s records";
};
namespace {
using Tracking = scope::GridTracking;
// At most 180 scheduled/partial rows, each at most 768 bytes, and
// generous metadata/trailer space. This is a preflight, not a FAT reservation;
// every append also checks the physical free space and preserves 8 KiB headroom.
constexpr uint64_t LogReserve = scope::GridCsvRow::ReserveBytes;
static_assert(sizeof(GridSession) <= 14000, "NET session must leave shared UI heap headroom");
void words(char *out, size_t capacity, const char *text) { std::snprintf(out, capacity, "%s", text); }
bool point(const void *context, unsigned index, ui::GridHistoryPoint &out) {
    const auto &s = *static_cast<const GridSession *>(context);
    scope::GridHistoryEntry entry;
    if (!s.history.point(index, entry)) return false;
    out.elapsedSeconds = entry.elapsedSeconds; out.rmsVolts = entry.rmsVolts; out.fundamentalHz = entry.fundamentalHz;
    out.flags = entry.flags; out.valid = entry.valid;
    for (unsigned m = 0; m < 3; ++m) { out.bandRms[m] = entry.bandRms[m]; out.peakHz[m] = entry.peakHz[m]; }
    return true;
}
bool append(GridSession &s, const void *data, size_t bytes) {
    if (!scope::GridCsvRow::canAppend(s.bytes, bytes) || !s.file.writeWithinHeadroom(data, bytes)) return false;
    s.bytes += bytes; return true;
}
bool header(GridSession &s) {
    char config[768];
    const unsigned c = s.view.channel;
    const int count = std::snprintf(config, sizeof config,
        "# OpenOSC NET scanner v1; elapsed time only, no RTC/UTC\n"
        "# Diagnostic 8-bit voltage measurement; not an IEC 61000-4-15 flickermeter or certified power-quality meter\n"
        "# AM unit=percent; FM unit=mHz; residual unit=V; band_rms=3..4Hz RMS; spectral peak=sine peak\n"
        "# CH%u, range_index=%u, probe=%lu/%lu, DC, 2s/div, 65536 points, rolling; overlapping analysis every 2s\n"
        "# DSP flags bits0..8; acquisition gap=65536, stale=131072, input_changed=262144\n",
        c + 1, s.preset.frontend.range[c], static_cast<unsigned long>(s.preset.probeNumerator[c]),
        static_cast<unsigned long>(s.preset.probeDenominator[c]));
    if (count < 0 || size_t(count) >= sizeof config || !append(s, config, size_t(count))) return false;
    const char *columns = scope::GridCsvRow::Columns;
    return append(s, columns, std::strlen(columns)) && s.file.sync();
}
bool row(GridSession &s, uint32_t seconds, uint64_t now) {
    scope::GridCsvRow csv;
    scope::GridHistoryEntry entry;
    if (!csv.encode(s.result, s.tracking, s.resultEndUs, s.samples, seconds, now, s.pendingFlags, entry) ||
        !append(s, csv.data(), csv.size())) return false;
    s.history.append(entry); s.pendingFlags = 0;
    return true;
}
}

bool ApplicationController::gridOwns() const { return grid_ && (grid_->running || grid_->restoring); }
bool ApplicationController::gridSaving() const { return grid_ && (grid_->logging || grid_->saving); }
const char *ApplicationController::gridLogPath() const { return gridSaving() ? grid_->file.path() : nullptr; }
bool ApplicationController::gridBusy() const { return gridOwns() || gridSaving(); }
void ApplicationController::openGrid(uint32_t now) {
    if (remote_ || state_.mode != MeasurementMode::Oscilloscope || data_.scopeRecording() || data_.zeroBusy() ||
        bodeOwns() || !cancelAuto(now)) {
        view_.notify(Tooltip::Unavailable, "NET: stop recording/calibration first", now); return;
    }
    if (!grid_) {
        void *memory = lv_malloc(sizeof(GridSession));
        if (!memory) { view_.notify(Tooltip::Unavailable, "NET: insufficient UI memory", now); return; }
        grid_ = new (memory) GridSession(fs_);
        grid_->view.channel = data_.scopeRequest().frontend.enabled[selectedChannel_] ? selectedChannel_ : selectedChannel_ ^ 1U;
        grid_->view.result = &grid_->result; grid_->view.spectra = grid_->spectra;
        grid_->view.historyContext = grid_; grid_->view.history = point;
        grid_->view.trendIntervalSeconds = grid_->view.historyIntervalSeconds = Tracking::RowSeconds;
        grid_->view.status = grid_->status; grid_->view.logStatus = grid_->logStatus;
    }
    grid_->closing = false;
    panel_ = Panel::Grid;
    readouts_.suspend(data_); ahead_.release();
    showGrid();
    if (!view_.gridVisible()) {
        closeGrid(now); // Release the session before allocating the notice.
        view_.notify(Tooltip::Unavailable, "NET: insufficient UI memory", now);
    }
}
void ApplicationController::startGrid(uint32_t now) {
    if (!grid_ || gridBusy() || remote_ || data_.zeroBusy() || data_.scopeRecording() || bodeOwns() || !cancelAuto(now)) return;
    auto &s = *grid_;
    s.original = data_.scopeRequest(); s.interleave = data_.interleaveMode(); s.held = data_.scopeHeld();
    s.preset = s.original;
    const unsigned c = s.view.channel;
    s.preset.setChannel(c, true); s.preset.setChannel(c ^ 1U, false);
    s.preset.frontend.interleave = s.preset.frontend.rangeBoost = false;
    s.preset.frontend.coupling[c] = scope::Coupling::Dc;
    s.preset.timebaseNs = 2000000000ULL; s.preset.recordPoints = 65536; s.preset.rollAuto = true;
    s.preset.trigger.mode = scope::TriggerMode::Auto; s.preset.trigger.type = scope::TriggerType::Edge;
    s.preset.trigger.channel = scope::Channel(c);
    s.bytes = 0; s.view.logFull = false;
    if (!s.file.begin(storage::Layout::Logs, "NET", "CSV", LogReserve)) {
        s.view.logFull = s.file.status() == DataStatus::NoSpace;
        words(s.status, sizeof s.status, s.view.logFull ? "NET needs 256 KiB free for a one-hour log" : "Cannot create NET log");
        words(s.logStatus, sizeof s.logStatus, "Existing files retained; free space in Recovery"); showGrid(); return;
    }
    s.logging = true;
    if (!header(s)) { cancelGridLog(); words(s.status, sizeof s.status, "NET header write failed; TMP retained"); showGrid(); return; }
    // A failed second start must never append the preceding session's last
    // result to its new file. Reset before attempting any hardware change.
    s.history.reset(); s.result = {}; std::fill(std::begin(s.spectra), std::end(s.spectra), 0.f);
    s.tracking.reset(data_.nowUs()); s.resultEndUs = 0; s.pendingFlags = 0; s.samples = 0;
    s.stoppedSeconds = 0; s.view.historyCursor = 0;
    readouts_.suspend(data_); ahead_.release();
    auto disabled = prefs_.scope.decoder; disabled.enabled = false;
    decoder_.configure(disabled); data_.attachBackground(nullptr); view_.decoder(false, disabled.view);
    // A held frame need not be discarded by an intermediate interleave change.
    data_.holdScope(true);
    s.restoring = true;
    if (!data_.selectInterleave(scope::InterleaveMode::Off) || !data_.resumeScope(s.preset)) {
        stopGrid(now, "NET capture could not start"); return;
    }
    s.restoring = false; s.running = true;
    s.analysisAt = now - 2000; s.syncAt = s.displayAt = now;
    words(s.status, sizeof s.status, "Filling 20-s history; DC; input range unchanged");
    std::snprintf(s.logStatus, sizeof s.logStatus, "Logging %s", s.file.path());
    data_.noteFrameDemand(now); showGrid();
}
void ApplicationController::stopGrid(uint32_t now, const char *reason) {
    if (!grid_) return;
    auto &s = *grid_;
    const bool wasRunning = s.running;
    if (wasRunning) {
        s.stoppedSeconds = std::min(Tracking::SessionSeconds, s.tracking.elapsed(data_.nowUs()));
    }
    s.running = false;
    if (wasRunning) s.restoring = true;
    if (reason) words(s.status, sizeof s.status, reason);
    if (s.logging) {
        s.finishing = true; s.stopReason = reason ? reason : "Stopped";
    }
    s.restoreAt = now - 250;
    serviceGrid(now);
}
void ApplicationController::closeGrid(uint32_t now) {
    if (!grid_) return;
    grid_->closing = true;
    stopGrid(now, "Stopped; restoring scope");
}
void ApplicationController::cancelGridLog() {
    if (!grid_) return;
    grid_->file.cancel(true); grid_->logging = grid_->saving = grid_->finishing = false;
    words(grid_->logStatus, sizeof grid_->logStatus, "Partial NET .TMP retained");
}
void ApplicationController::showGrid() {
    if (!grid_ || !uiReady_ || panel_ != Panel::Grid) return;
    auto &s = *grid_;
    s.view.running = s.running; s.view.logging = s.logging || s.saving;
    s.view.elapsedSeconds = s.running ? std::min(Tracking::SessionSeconds, s.tracking.elapsed(data_.nowUs())) : s.stoppedSeconds;
    s.view.remainingSeconds = Tracking::SessionSeconds - s.view.elapsedSeconds;
    const uint64_t end = s.running ? data_.nowUs() : s.tracking.startUs + uint64_t(s.stoppedSeconds) * 1000000;
    s.view.coveragePercent = s.tracking.coverage(end);
    s.view.historyCount = s.history.rows;
    if (s.view.historyCursor >= s.view.historyCount) s.view.historyCursor = s.view.historyCount ? s.view.historyCount - 1 : 0;
    if (!view_.gridPlot(s.view)) words(s.status, sizeof s.status, "NET display allocation failed");
}
void ApplicationController::serviceGrid(uint32_t now) {
    if (!grid_) return;
    auto &s = *grid_;
    if (s.restoring && uint32_t(now - s.restoreAt) >= 250) {
        s.restoreAt = now; data_.holdScope(true);
        const bool restored = data_.selectInterleave(s.interleave) && data_.stageScope(s.original) &&
                              (s.held || data_.resumeScope(s.original));
        if (restored) { s.restoring = false; configureDecoder(); dataRefresh_ = true; }
        else words(s.status, sizeof s.status, "Restoring original scope settings; retrying");
    }
    if (s.finishing && !shots_.busy()) {
        // Stop on an exact deadline still writes its row. A delayed main loop
        // drains missed deadlines one per pass, preserving watchdog/UI service.
        if (s.tracking.due(s.stoppedSeconds)) {
            if (row(s, s.tracking.nextRowSeconds, data_.nowUs())) s.tracking.rowWritten();
            else { cancelGridLog(); words(s.logStatus, sizeof s.logStatus, "Write failed; NET .TMP retained"); }
        } else {
            bool written = !s.stoppedSeconds || !(s.stoppedSeconds % Tracking::RowSeconds) || row(s, s.stoppedSeconds, data_.nowUs());
            char end[160]; const int n = std::snprintf(end, sizeof end, "# stopped_elapsed_s=%lu; reason=%s\n",
                static_cast<unsigned long>(s.stoppedSeconds), s.stopReason);
            written = written && n > 0 && size_t(n) < sizeof end && append(s, end, size_t(n)) && s.file.sync();
            s.finishing = s.logging = false;
            if (written) { s.saving = true; words(s.logStatus, sizeof s.logStatus, "Verifying saved CSV..."); }
            else { s.file.cancel(true); words(s.logStatus, sizeof s.logStatus, "Write failed; NET .TMP retained"); }
        }
    }
    if (s.saving && !shots_.busy()) {
        const auto saved = s.file.commitStep();
        if (saved != DataStatus::Busy) {
            s.saving = false;
            if (saved == DataStatus::Ok) std::snprintf(s.logStatus, sizeof s.logStatus, "Saved %s", s.file.path());
            else { s.file.cancel(true); words(s.logStatus, sizeof s.logStatus, "Verification failed; NET .TMP retained"); }
        }
    }
    if (s.closing && !s.restoring) {
        if (panel_ == Panel::Grid) { panel_ = Panel::None; if (uiReady_) view_.measurement(state_); dataRefresh_ = true; }
        if (!s.saving && !s.logging) { s.~GridSession(); lv_free(grid_); grid_ = nullptr; }
        return;
    }
    if (s.running) {
        const uint64_t clock = data_.nowUs();
        const uint32_t elapsed = std::min(Tracking::SessionSeconds, s.tracking.elapsed(clock));
        if (!data_.scopeRequest().same(s.preset) || data_.scopeHeld() || data_.zeroBusy()) {
            s.pendingFlags |= Tracking::InputChanged; stopGrid(now, "Input changed; session stopped"); return;
        }
        data_.noteFrameDemand(now);
        if (uint32_t(now - s.analysisAt) >= 2000 && !shots_.busy()) {
            s.analysisAt = now;
            scope::FrameLease lease;
            if (data_.acquireScope(lease)) {
                const auto &frame = lease.view(); const auto &m = frame.metadata();
                const auto observation = s.tracking.observe(m, s.view.channel);
                if (observation == Tracking::Observation::Changed) {
                    lease.release(); s.pendingFlags |= Tracking::InputChanged;
                    stopGrid(now, "Input scale/rate changed; session stopped"); return;
                }
                if (observation == Tracking::Observation::New) {
                    s.pendingFlags |= s.tracking.lastFlags;
                    const double duration = double(m.samples) / m.samplesPerSecond.value();
                    if (duration >= 19.0 && m.samples >= 62000) {
                        auto &scratch = plot::applicationSpectrum();
                        scope::GridAnalyzer::calculate(scratch, frame, scope::Channel(s.view.channel), s.result);
                        if (s.result.valid) s.pendingFlags &= ~unsigned(scope::GridResult::ShortWindow);
                        std::copy(scratch.amplitude, scratch.amplitude + 3 * scope::GridResult::SpectrumBins, s.spectra);
                        s.resultEndUs = s.tracking.endUs; s.samples = m.samples;
                        s.result.flags |= s.tracking.lastFlags;
                        words(s.status, sizeof s.status, s.result.valid ? "Live: 20-s window; 2-s update; 3-4Hz band" : "No usable 50-Hz carrier; check range and signal");
                    } else {
                        s.result.valid = false; s.pendingFlags |= scope::GridResult::ShortWindow;
                        words(s.status, sizeof s.status, "Filling continuous 20-s history");
                    }
                }
                lease.release();
            }
            if (s.tracking.stale(clock)) {
                s.result.valid = false; s.pendingFlags |= Tracking::Stale;
                words(s.status, sizeof s.status, "No fresh samples; gap recorded");
            }
        }
        // Emit at most one row per loop; a delayed loop preserves each missing
        // interval explicitly without a burst of file work inside one tick.
        if (s.logging && s.tracking.due(elapsed) && !shots_.busy()) {
            if (!row(s, s.tracking.nextRowSeconds, clock)) {
                s.view.logFull = s.file.status() == DataStatus::NoSpace;
                s.file.cancel(true); s.logging = false;
                words(s.logStatus, sizeof s.logStatus, "Write failed/full; NET .TMP retained");
                stopGrid(now, "Log stopped; space or I/O error"); return;
            }
            s.tracking.rowWritten();
        }
        if (s.logging && uint32_t(now - s.syncAt) >= 60000 && !shots_.busy()) {
            s.syncAt = now;
            if (!s.file.sync()) {
                s.file.cancel(true); s.logging = false;
                words(s.logStatus, sizeof s.logStatus, "Sync failed; NET .TMP retained");
                stopGrid(now, "Storage error; session stopped"); return;
            }
        }
        if (elapsed >= Tracking::SessionSeconds && !s.tracking.due(elapsed)) { stopGrid(now, "One-hour session complete"); return; }
    }
    if (uint32_t(now - s.displayAt) >= 500) { s.displayAt = now; showGrid(); }
}
ui::SoftKeys ApplicationController::gridSoftKeys() const {
    ui::SoftKeys keys;
    const bool running = grid_ && grid_->running;
    keys.keys[0] = {running ? "Stop" : "Start", "1h NET", running || !gridBusy()};
    keys.keys[1] = {"Metric", "AM / FM / V", true};
    keys.keys[2] = {"View", "FFT/1h/Log", true};
    keys.keys[3] = {"Exit", "Restore scope", true};
    return keys;
}
void ApplicationController::gridKeys(const KeyEvents &events, uint32_t keys, uint32_t now) {
    if (!grid_) return;
    if ((events.shortPress | events.longPress) & Keypad::Mode || keys & Keypad::F4) { closeGrid(now); return; }
    if (events.longPress & Keypad::HoldSave) { startScreenshot(now); return; }
    auto &s = *grid_;
    if (keys & Keypad::F1) { if (s.running) stopGrid(now, "Stopped by user"); else startGrid(now); }
    if (keys & Keypad::F2) s.view.metric = scope::GridMetric((unsigned(s.view.metric) + 1) % 3);
    if (keys & Keypad::F3) { s.view.page = ui::GridPage((unsigned(s.view.page) + 1) % 3); s.view.historyCursor = 0; }
    const int move = keys & (Keypad::Right | Keypad::Down) ? 1 : keys & (Keypad::Left | Keypad::Up) ? -1 : 0;
    if (move) {
        unsigned &cursor = s.view.page == ui::GridPage::Spectrum ? s.view.cursorBin : s.view.historyCursor;
        const unsigned count = s.view.page == ui::GridPage::Spectrum ? scope::GridResult::SpectrumBins : s.view.historyCount;
        if (move < 0 && cursor) --cursor;
        else if (move > 0 && cursor + 1 < count) ++cursor;
    }
    showGrid();
}
} // namespace openosc
