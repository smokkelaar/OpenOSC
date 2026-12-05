#pragma once
#include "openosc/acquisition/grid.hpp"
#include "openosc/settings/theme.hpp"
#include "lvgl.h"

namespace openosc::ui {
enum class GridPage : uint8_t { Spectrum, Trend, History };

// Read one chronological history entry without a second history array in the UI.
// Invalid entries are gaps, never zero measurements. Time is elapsed session time.
struct GridHistoryPoint {
    uint32_t elapsedSeconds = 0;
    float bandRms[3]{}, peakHz[3]{};
    float rmsVolts = 0, fundamentalHz = 0;
    unsigned flags = 0;
    bool valid = false;
};
struct GridViewData {
    const scope::GridResult *result = nullptr;
    const float *spectra = nullptr; // metric-major: 3 x GridResult::SpectrumBins, 0..10 Hz.
    const void *historyContext = nullptr;
    bool (*history)(const void *, unsigned, GridHistoryPoint &) = nullptr;
    const char *status = "Idle", *logStatus = "Not logging";
    unsigned historyCount = 0, historyCursor = 0, cursorBin = 89, channel = 0;
    unsigned trendIntervalSeconds = 20, historyIntervalSeconds = 20;
    uint32_t elapsedSeconds = 0, remainingSeconds = 3600;
    float coveragePercent = 0;
    GridPage page = GridPage::Spectrum;
    scope::GridMetric metric = scope::GridMetric::Amplitude;
    bool running = false, logging = false, logFull = false;
};

// A 320x188 overlay. Allocated only while NET is open; all signal/history arrays
// remain with the acquisition session. Drawing does no DSP or file access.
class GridView {
public:
    static constexpr int Top = 20, Height = 188, Left = 42, Right = 314;
    static constexpr int PlotTop = 35, PlotBottom = 128;
    bool create(lv_obj_t *parent, const Theme &theme);
    void clear() { if (root_) lv_obj_delete(root_); root_ = nullptr; }
    void colors(const Theme &theme);
    void show(const GridViewData &data);
    void hide() { if (root_) lv_obj_set_hidden(root_, true); }
    bool visible() const { return root_ && !lv_obj_is_hidden(root_); }
    const GridViewData &data() const { return data_; }
    static const char *metricName(scope::GridMetric metric);
    static const char *metricUnit(scope::GridMetric metric);
    static const char *quality(unsigned flags, bool valid);
    static int spectrumX(double hz);
    static int plotY(double value, double maximum);
    static void elapsed(uint32_t seconds, char *out, size_t capacity);

private:
    static void draw(lv_event_t *event);
    [[gnu::noinline]] void header(lv_layer_t *layer) const;
    [[gnu::noinline]] void spectrum(lv_layer_t *layer) const;
    [[gnu::noinline]] void trend(lv_layer_t *layer) const;
    [[gnu::noinline]] void history(lv_layer_t *layer) const;
    [[gnu::noinline]] void footer(lv_layer_t *layer) const;
    bool point(unsigned index, GridHistoryPoint &out) const;
    lv_obj_t *root_ = nullptr;
    GridViewData data_;
    uint32_t background_ = 0, foreground_ = 0, grid_ = 0, accent_ = 0, muted_ = 0, warning_ = 0;
};
static_assert(sizeof(GridView) <= 128, "NET view must not own signal or history buffers");
} // namespace openosc::ui
