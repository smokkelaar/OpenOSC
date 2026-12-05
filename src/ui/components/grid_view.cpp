#include "openosc/ui/components/grid_view.hpp"
#include "openosc/ui/components/elements.hpp"
#include "openosc/ui/components/text_fit.hpp"
#include "openosc/data/decimal.hpp"
#include "openosc/acquisition/grid_tracking.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace openosc::ui {
namespace {
using Result = scope::GridResult;
using Metric = scope::GridMetric;
void text(lv_layer_t *layer, const char *s, int x, int y, int width, uint32_t color,
          lv_text_align_t align = LV_TEXT_ALIGN_LEFT, unsigned font = 12) {
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = Elements::font(font); d.color = lv_color_hex(color);
    d.text = s ? s : ""; d.text_local = 1; d.align = align;
    TextDiagnostics::drawn("GridView", d.text, d.font, width);
    lv_area_t a{lv_coord_t(x), lv_coord_t(y), lv_coord_t(x + width - 1), lv_coord_t(y + 13)};
    lv_draw_label(layer, &d, &a);
}
void line(lv_layer_t *layer, int x1, int y1, int x2, int y2, uint32_t color, int width = 1) {
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = lv_color_hex(color); d.width = width;
    d.p1 = {lv_value_precise_t(x1), lv_value_precise_t(y1)};
    d.p2 = {lv_value_precise_t(x2), lv_value_precise_t(y2)};
    lv_draw_line(layer, &d);
}
void box(lv_layer_t *layer, int x1, int y1, int x2, int y2, uint32_t color, lv_opa_t opacity = LV_OPA_COVER) {
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d); d.bg_color = lv_color_hex(color); d.bg_opa = opacity;
    lv_area_t a{lv_coord_t(x1), lv_coord_t(y1), lv_coord_t(x2), lv_coord_t(y2)};
    lv_draw_rect(layer, &d, &a);
}
void value(double n, char *out, size_t capacity, unsigned decimals = 3) {
    if (!std::isfinite(n)) { std::snprintf(out, capacity, "--"); return; }
    // Fixed values for useful small signals, bounded scientific form at extremes.
    if (std::abs(n) >= 10000 || (n != 0 && std::abs(n) < .001)) Decimal::number(n, out, capacity, 3);
    else Decimal::fixed(n, decimals, out, capacity);
}
void wrapped(lv_layer_t *layer, const char *message, int y, uint32_t color) {
    // Controller notices are short English status messages, but may need three
    // lines on the 320-pixel screen. Keep every line inside the plot bounds.
    const char *next = message ? message : "Waiting";
    for (unsigned row = 0; *next && row < 4; ++row) {
        char part[96]; unsigned count = 0;
        while (next[count] && count < sizeof part - 1) {
            part[count] = next[count]; part[count + 1] = 0;
            if (Elements::textWidth(part, 12) > GridView::Right - GridView::Left - 6) break;
            ++count;
        }
        if (next[count] && count) {
            unsigned space = count;
            while (space && next[space] != ' ') --space;
            if (space) count = space;
        }
        if (!count) count = 1;
        part[count] = 0;
        text(layer, part, GridView::Left + 3, y + row * 14, GridView::Right - GridView::Left - 6, color);
        next += count; while (*next == ' ') ++next;
    }
}
double ceiling(double maximum) {
    if (!(maximum > 0) || !std::isfinite(maximum)) return 1;
    const double mag = std::pow(10.0, std::floor(std::log10(maximum)));
    for (double n : {1.0, 2.0, 5.0, 10.0}) if (n * mag >= maximum * 1.05) return n * mag;
    return 10 * mag;
}
unsigned metricIndex(Metric metric) { return std::min(unsigned(metric), 2U); }
void axes(lv_layer_t *layer, double maximum, uint32_t ink, uint32_t grid) {
    for (unsigned i = 0; i < 3; ++i) {
        const double ordinate = maximum * (2 - i) / 2;
        const int y = GridView::plotY(ordinate, maximum);
        line(layer, GridView::Left, y, GridView::Right, y, grid);
        char number[18]; value(ordinate, number, sizeof number, ordinate < .1 ? 3 : 2);
        text(layer, number, 0, y - 6, GridView::Left - 4, ink, LV_TEXT_ALIGN_RIGHT);
    }
    line(layer, GridView::Left, GridView::Top + GridView::PlotTop, GridView::Left,
         GridView::Top + GridView::PlotBottom, grid);
}
} // namespace

const char *GridView::metricName(Metric metric) {
    return metric == Metric::Frequency ? "FM" : metric == Metric::Residual ? "Residual" : "AM";
}
const char *GridView::metricUnit(Metric metric) {
    return metric == Metric::Frequency ? "mHz" : metric == Metric::Residual ? "V" : "%";
}
const char *GridView::quality(unsigned flags, bool valid) {
    if (flags & scope::GridTracking::InputChanged) return "INPUT CHANGED";
    if (flags & scope::GridTracking::Stale) return "STALE / GAP";
    if (flags & Result::Clipped) return "CLIPPED";
    if (flags & Result::CarrierMissing) return "NO 50 Hz";
    if (flags & Result::LowSignal) return "LOW SIGNAL";
    if (flags & Result::InvalidInput) return "INVALID INPUT";
    if (flags & scope::GridTracking::Gap) return valid ? "PARTIAL / GAP" : "ACQUISITION GAP";
    if (!valid) return "NO VALID DATA";
    if (flags & Result::Uncalibrated) return "UNCALIBRATED";
    if (flags & Result::AcCoupled) return "AC: LF V INVALID";
    if (flags & Result::ShortWindow) return "SHORT WINDOW";
    if (flags & Result::BandwidthLimited) return "BAND LIMITED";
    if (flags & Result::TimingUnverified) return "TIMING UNVERIFIED";
    return "VALID WINDOW";
}
void GridView::elapsed(uint32_t seconds, char *out, size_t capacity) {
    std::snprintf(out, capacity, "%02lu:%02lu:%02lu", static_cast<unsigned long>(seconds / 3600),
                  static_cast<unsigned long>((seconds / 60) % 60), static_cast<unsigned long>(seconds % 60));
}
int GridView::spectrumX(double hz) {
    if (!std::isfinite(hz)) return Left;
    return Left + int(std::lround(std::clamp(hz / Result::MaximumFrequencyHz, 0.0, 1.0) * (Right - Left)));
}
int GridView::plotY(double n, double maximum) {
    if (!std::isfinite(n) || !(maximum > 0)) return Top + PlotBottom;
    return Top + PlotBottom - int(std::lround(std::clamp(n / maximum, 0.0, 1.0) * (PlotBottom - PlotTop)));
}
bool GridView::create(lv_obj_t *parent, const Theme &theme) {
    // LVGL may assert inside its allocator before returning a null object.
    // Reserve room for the root, event descriptor and its few styles first.
    lv_mem_monitor_t memory{}; lv_mem_monitor(&memory);
    if (memory.free_biggest_size < 2048) return false;
    root_ = lv_obj_create(parent);
    if (!root_) return false;
    lv_obj_remove_style_all(root_); lv_obj_set_pos(root_, 0, Top); lv_obj_set_size(root_, 320, Height);
    lv_obj_set_scrollable(root_, false); lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(root_, draw, LV_EVENT_DRAW_MAIN, this);
    colors(theme); lv_obj_set_hidden(root_, true);
    return true;
}
void GridView::colors(const Theme &theme) {
    background_ = theme.background; foreground_ = theme.foreground; grid_ = theme.grid;
    accent_ = theme.channel2; muted_ = theme.muted; warning_ = 0xf59e0b;
    if (root_) { lv_obj_set_style_bg_color(root_, lv_color_hex(background_), 0); lv_obj_invalidate(root_); }
}
void GridView::show(const GridViewData &data) {
    data_ = data;
    if (!root_) return;
    lv_obj_set_hidden(root_, false); lv_obj_move_foreground(root_); lv_obj_invalidate(root_);
}
bool GridView::point(unsigned index, GridHistoryPoint &out) const {
    if (!data_.history || index >= data_.historyCount) return false;
    return data_.history(data_.historyContext, index, out);
}
void GridView::draw(lv_event_t *event) {
    const auto &self = *static_cast<GridView *>(lv_event_get_user_data(event));
    auto *layer = lv_event_get_layer(event);
    self.header(layer);
    if (self.data_.page == GridPage::History) self.history(layer);
    else if (self.data_.page == GridPage::Trend) self.trend(layer);
    else self.spectrum(layer);
    self.footer(layer);
}
void GridView::header(lv_layer_t *layer) const {
    const auto &d = data_;
    char title[48], time[20]; elapsed(d.elapsedSeconds, time, sizeof time);
    const char *page = d.page == GridPage::Trend ? "3-4 Hz RMS" : d.page == GridPage::History ? "history" : "spectrum";
    std::snprintf(title, sizeof title, "%s %s [%s%s]", metricName(d.metric), page, metricUnit(d.metric),
                  d.page == GridPage::Spectrum ? " pk" : "");
    text(layer, title, 4, Top + 1, 222, foreground_);
    text(layer, time, 228, Top + 1, 88, d.running ? accent_ : muted_, LV_TEXT_ALIGN_RIGHT);
    char volts[18], hz[18], summary[64];
    const auto *r = d.result;
    value(r && r->valid && !(r->flags & Result::Uncalibrated) ? r->rmsVolts : NAN, volts, sizeof volts, 2);
    value(r && r->valid ? r->fundamentalHz : NAN, hz, sizeof hz, 3);
    std::snprintf(summary, sizeof summary, "CH%u  %s V RMS   %s Hz", std::min(d.channel, 1U) + 1, volts, hz);
    text(layer, summary, 4, Top + 16, 312, muted_);
}
void GridView::spectrum(lv_layer_t *layer) const {
    const auto &d = data_; const auto *r = d.result; const unsigned m = metricIndex(d.metric);
    const float *values = d.spectra ? d.spectra + m * Result::SpectrumBins : nullptr;
    bool any = false; double maximum = 0;
    if (r && r->valid && values) for (unsigned i = 1; i < Result::SpectrumBins; ++i)
        if (std::isfinite(values[i]) && values[i] >= 0) { any = true; maximum = std::max(maximum, double(values[i])); }
    maximum = ceiling(maximum);
    box(layer, spectrumX(3), Top + PlotTop, spectrumX(4), Top + PlotBottom, accent_, LV_OPA_10);
    axes(layer, maximum, muted_, grid_);
    for (unsigned hz : {0U, 2U, 4U, 6U, 8U, 10U}) {
        const int x = spectrumX(hz); char s[10]; std::snprintf(s, sizeof s, "%u", hz);
        text(layer, s, std::max(Left - 4, x - 12), Top + 130, hz == 10 ? 16 : 24, muted_, LV_TEXT_ALIGN_CENTER);
    }
    text(layer, "Hz", 3, Top + 130, Left - 8, muted_, LV_TEXT_ALIGN_RIGHT);
    bool previous = false; int px = 0, py = 0;
    if (any) for (unsigned i = 1; i < Result::SpectrumBins; ++i) {
        if (!std::isfinite(values[i]) || values[i] < 0) { previous = false; continue; }
        const int x = spectrumX(i * Result::MaximumFrequencyHz / (Result::SpectrumBins - 1));
        const int y = plotY(values[i], maximum);
        if (previous) line(layer, px, py, x, y, accent_);
        previous = true; px = x; py = y;
    }
    if (!any) wrapped(layer, d.metric == Metric::Residual && r && (r->flags & (Result::AcCoupled | Result::Uncalibrated))
                        ? "DC + calibration needed for LF volts" : d.status,
                   Top + PlotTop + 18, warning_);
    const unsigned cursor = std::clamp(d.cursorBin, 1U, Result::SpectrumBins - 1);
    const double hz = cursor * Result::MaximumFrequencyHz / (Result::SpectrumBins - 1);
    const int cx = spectrumX(hz);
    if (any) line(layer, cx, Top + PlotTop, cx, Top + PlotBottom, foreground_);
    char ordinate[18], cursorHz[18], lineText[80]; value(any ? values[cursor] : NAN, ordinate, sizeof ordinate);
    value(hz, cursorHz, sizeof cursorHz, 2);
    std::snprintf(lineText, sizeof lineText, "Cursor %s Hz: %s %s pk", cursorHz, ordinate, metricUnit(d.metric));
    text(layer, lineText, 4, Top + 144, 312, foreground_);
    char rms[18], resolution[18]; value(r && r->valid ? r->bandRms[m] : NAN, rms, sizeof rms);
    value(r && r->valid ? r->resolutionHz : NAN, resolution, sizeof resolution, 2);
    std::snprintf(lineText, sizeof lineText, "3-4 Hz: %s %s RMS  Res %s Hz", rms, metricUnit(d.metric), resolution);
    text(layer, lineText, 4, Top + 159, 312, muted_);
}
void GridView::trend(lv_layer_t *layer) const {
    const auto &d = data_; const unsigned m = metricIndex(d.metric);
    double maximum = 0; GridHistoryPoint p; bool any = false;
    // At most the controller's hour history; protects paint time for corrupt counts.
    const unsigned count = std::min(d.historyCount, 1440U);
    for (unsigned i = 0; i < count; ++i) if (point(i, p) && p.valid && std::isfinite(p.bandRms[m]) && p.bandRms[m] >= 0) {
        any = true; maximum = std::max(maximum, double(p.bandRms[m]));
    }
    maximum = ceiling(maximum); axes(layer, maximum, muted_, grid_);
    const uint32_t extent = std::max<uint32_t>(3600U, d.elapsedSeconds);
    const auto xAt = [&](uint32_t seconds) { return Left + int(std::min(double(seconds) / extent, 1.0) * (Right - Left)); };
    bool previous = false; int px = 0, py = 0;
    uint32_t previousTime = 0;
    for (unsigned i = 0; i < count; ++i) {
        if (!point(i, p)) { previous = false; continue; }
        const int x = xAt(p.elapsedSeconds);
        if (!p.valid || !std::isfinite(p.bandRms[m]) || p.bandRms[m] < 0) {
            line(layer, x, Top + PlotBottom - 2, x, Top + PlotBottom + 2, warning_); previous = false; continue;
        }
        const int y = plotY(p.bandRms[m], maximum);
        const bool gap = p.flags & (scope::GridTracking::Gap | scope::GridTracking::Stale | scope::GridTracking::InputChanged);
        if (gap) line(layer, x, Top + PlotBottom - 2, x, Top + PlotBottom + 2, warning_);
        // History samples may be widely separated; never bridge explicit invalid entries or time reversal.
        if (previous && !gap && p.elapsedSeconds > previousTime) line(layer, px, py, x, y, accent_);
        else box(layer, x, y - 1, x + 1, y + 1, accent_);
        previous = !gap; previousTime = p.elapsedSeconds; px = x; py = y;
    }
    for (unsigned minute : {0U, 15U, 30U, 45U, 60U}) {
        char label[8]; std::snprintf(label, sizeof label, "%um", minute);
        text(layer, label, std::clamp(xAt(minute * 60) - 13, Left - 4, Right - 25), Top + 130, 28, muted_, LV_TEXT_ALIGN_CENTER);
    }
    if (!any) text(layer, "No valid trend yet; gaps stay empty", Left + 3, Top + 74, Right - Left - 6, muted_);
    char label[88], number[18], time[20];
    if (point(d.historyCursor, p)) {
        elapsed(p.elapsedSeconds, time, sizeof time); value(p.valid ? p.bandRms[m] : NAN, number, sizeof number);
        const int cx = xAt(p.elapsedSeconds); line(layer, cx, Top + PlotTop, cx, Top + PlotBottom, foreground_);
        const bool gap = !p.valid || (p.flags & (scope::GridTracking::Gap | scope::GridTracking::Stale | scope::GridTracking::InputChanged));
        std::snprintf(label, sizeof label, "%s  %s %s RMS  %s", time, number, metricUnit(d.metric), gap ? "GAP" : "");
    } else std::snprintf(label, sizeof label, "Arrows: select saved interval");
    text(layer, label, 4, Top + 144, 312, foreground_);
    const float coverage = std::isfinite(d.coveragePercent) ? std::clamp(d.coveragePercent, 0.0f, 100.0f) : 0;
    value(coverage, number, sizeof number, 1);
    std::snprintf(label, sizeof label, "%u-s windows | coverage %s%%", d.trendIntervalSeconds, number);
    text(layer, label, 4, Top + 159, 312, muted_);
}
void GridView::history(lv_layer_t *layer) const {
    const auto &d = data_; const unsigned m = metricIndex(d.metric);
    GridHistoryPoint p; const bool have = point(d.historyCursor, p);
    char label[88], time[20], number[18];
    elapsed(have ? p.elapsedSeconds : 0, time, sizeof time);
    std::snprintf(label, sizeof label, "Entry %u/%u  +%s", have ? d.historyCursor + 1 : 0, d.historyCount, time);
    text(layer, label, 4, Top + 36, 312, foreground_);
    value(have && p.valid ? p.bandRms[m] : NAN, number, sizeof number);
    std::snprintf(label, sizeof label, "3-4 Hz band: %s %s RMS", number, metricUnit(d.metric));
    text(layer, label, 4, Top + 52, 312, accent_);
    value(have && p.valid ? p.peakHz[m] : NAN, number, sizeof number, 2);
    std::snprintf(label, sizeof label, "Strongest low-frequency peak: %s Hz", number);
    text(layer, label, 4, Top + 68, 312, foreground_);
    text(layer, quality(have ? p.flags : 0, have && p.valid), 4, Top + 84, 312, have && p.valid && !p.flags ? muted_ : warning_);
    elapsed(d.remainingSeconds, time, sizeof time);
    value(std::isfinite(d.coveragePercent) ? double(std::clamp(d.coveragePercent, 0.0f, 100.0f)) : 0,
          number, sizeof number, 1);
    std::snprintf(label, sizeof label, "Time left %s  Coverage %s%%", time, number);
    text(layer, label, 4, Top + 103, 312, muted_);
    text(layer, d.logFull ? "LOG FULL: CSV recording stopped" : d.logging ? "CSV logging active" : "CSV logging inactive", 4, Top + 119, 312,
         d.logFull ? warning_ : muted_);
    // Long paths/messages belong in controller notices; this row always remains readable.
    const char *log = d.logStatus ? d.logStatus : "";
    char shortLog[51]; std::snprintf(shortLog, sizeof shortLog, "%.50s", log);
    while (Elements::textWidth(shortLog, 12) > 312 && *shortLog) shortLog[std::strlen(shortLog) - 1] = 0;
    text(layer, shortLog, 4, Top + 135, 312, muted_);
    std::snprintf(label, sizeof label, "%u-s windows | elapsed session time", d.historyIntervalSeconds);
    text(layer, label, 4, Top + 153, 312, muted_);
}
void GridView::footer(lv_layer_t *layer) const {
    const auto &d = data_; const auto *r = d.result;
    char label[80];
    const char *state = d.logFull ? "LOG FULL" : d.running ? "RUN" : "STOP";
    const char *note = (!d.running && d.status) || !r ? (d.status ? d.status : "Waiting") : quality(r->flags, r->valid);
    std::snprintf(label, sizeof label, "%s | %s", state, note);
    text(layer, label, 4, Top + 174, 312, r && r->valid && !r->flags ? muted_ : warning_, LV_TEXT_ALIGN_LEFT,
         Elements::textWidth(label, 12) <= 312 ? 12 : 11);
}
} // namespace openosc::ui
