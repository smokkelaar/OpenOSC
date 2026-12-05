// The main screens in every language of locales/languages.json, drawn by the real views
// (scripts/test_ui_screens.py builds and runs this): Scope with a record, its FFT and Trigger panel,
// the DMM digital, analog and live trend, the generator and its Wave panel, the Bode plot, results and table, the
// decoder's panel, table and strip with decoded events, and a long notice.
// Gate for each language: no critical overflow (a setting, value, reading, state or warning that does
// not fit: ui::TextDiagnostics), no label clipped (one ending in an ellipsis is a name and allowed) or
// outside its parent or the screen, no text shortened by its buffer (i18n::truncations).
// argv[1]: the output directory (report.tsv; with --screenshots, <code>-<screen>.bmp).
#include "openosc/decode/protocols/types.hpp"
#include "openosc/decode/result.hpp"
#include "openosc/generator/waveform.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/ui/application_view.hpp"
#include "openosc/ui/components/menu_row.hpp"
#include "openosc/ui/components/text_fit.hpp"
#include "openosc/ui/editors/decoder_properties.hpp"
#include "openosc/ui/editors/generator_editor.hpp"
#include "openosc/ui/editors/meter_properties.hpp"
#include "openosc/ui/editors/trigger_editor.hpp"
#include "openosc/ui/editors/scope_actions.hpp"
#include "openosc/acquisition/grid_tracking.hpp"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace openosc;

namespace {
bool gridHistory(const void *, unsigned i, ui::GridHistoryPoint &out) {
    if (i >= 180) return false;
    out.elapsedSeconds = i * 20;
    out.valid = !(i >= 90 && i < 96); // A visibly empty time interval, never filled with zero.
    out.flags = out.valid ? scope::GridResult::TimingUnverified : scope::GridResult::InvalidInput;
    if (i == 120) out.flags |= scope::GridTracking::Gap; // Valid window following an acquisition gap.
    out.rmsVolts = 230; out.fundamentalHz = 50;
    for (unsigned m = 0; m < 3; ++m) {
        out.bandRms[m] = float(.01 + .2 * std::exp(-std::pow((double(i) - 125) / 30, 2)));
        out.peakHz[m] = 3.5;
    }
    return true;
}
bool gridGeometry() {
    char time[20]; ui::GridView::elapsed(86400, time, sizeof time);
    return !std::strcmp(time, "24:00:00") &&
        ui::GridView::spectrumX(0) == ui::GridView::Left &&
        ui::GridView::spectrumX(10) == ui::GridView::Right &&
        ui::GridView::plotY(.001, .002) > ui::GridView::Top + ui::GridView::PlotTop &&
        ui::GridView::plotY(.001, .002) < ui::GridView::Top + ui::GridView::PlotBottom &&
        !std::strcmp(ui::GridView::quality(scope::GridResult::Clipped | scope::GridResult::TimingUnverified, true), "CLIPPED") &&
        !std::strcmp(ui::GridView::quality(scope::GridTracking::Gap | scope::GridResult::TimingUnverified, true), "PARTIAL / GAP") &&
        !std::strcmp(ui::GridView::quality(scope::GridResult::InvalidInput, false), "INVALID INPUT");
}
uint16_t screens[2][320 * 240];
const uint16_t *front = screens[0];
void flush(lv_display_t *display, const lv_area_t *, uint8_t *data) {
    front = reinterpret_cast<const uint16_t *>(data);
    lv_display_flush_ready(display);
}
std::string directory;
bool screenshots = false;
std::string language, screen;
struct Finding { std::string language, screen, component, reason, text; int boxWidth, width; };
std::vector<Finding> findings;
unsigned clipped = 0;

bool menuGlyphs(lv_display_t *display) {
    auto *panel = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, 320, 240);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    ui::MenuPalette palette;
    palette.text = 0xffffff;
    ui::MenuRow row;
    const auto drawsAboveLine = [&](int child) {
        lv_area_t bounds;
        lv_obj_get_coords(lv_obj_get_child(row.root(), child), &bounds);
        for (int y = bounds.y1 - 3; y < bounds.y1; ++y)
            for (int x = bounds.x1; x <= bounds.x2; ++x)
                if (front[y * 320 + x]) return true;
        return false;
    };
    const auto language = i18n::language();
    i18n::select(i18n::find("ru"));
    row.update(panel, 16, 22, "Й", "", false, palette);
    lv_refr_now(display);
    const bool accentVisible = drawsAboveLine(0);
    i18n::select(i18n::find("zh-CN"));
    row.update(panel, 16, 22, "", "制", false, palette);
    lv_refr_now(display);
    const bool cjkVisible = drawsAboveLine(1);
    i18n::select(language);
    lv_obj_delete(panel);
    return accentVisible && cjkVisible;
}

void bmp(const std::string &path) { // 24-bit, bottom-up rows.
    auto *file = std::fopen(path.c_str(), "wb");
    if (!file) return;
    const uint32_t size = 54 + 320 * 3 * 240;
    const uint8_t header[54] = {'B', 'M', uint8_t(size), uint8_t(size >> 8), uint8_t(size >> 16), 0, 0, 0, 0, 0, 54, 0, 0, 0,
                                40, 0, 0, 0, 0x40, 1, 0, 0, 240, 0, 0, 0, 1, 0, 24, 0};
    std::fwrite(header, 1, sizeof header, file);
    for (int y = 239; y >= 0; --y)
        for (int x = 0; x < 320; ++x) {
            const uint16_t p = front[y * 320 + x];
            const uint8_t bgr[3] = {uint8_t((p & 0x1F) << 3), uint8_t(((p >> 5) & 0x3F) << 2), uint8_t((p >> 11) << 3)};
            std::fwrite(bgr, 1, 3, file);
        }
    std::fclose(file);
}
bool visible(lv_obj_t *o) {
    for (; o; o = lv_obj_get_parent(o)) if (lv_obj_is_hidden(o)) return false;
    return true;
}
// Every visible label: its text within its box (wrapped within its height), the box within its parent
// (unless that lets children out) and the screen.
void labels(lv_obj_t *object) {
    if (!visible(object)) return;
    if (lv_obj_check_type(object, &lv_label_class)) {
        const char *text = lv_label_get_text(object);
        lv_area_t area, parent;
        lv_obj_get_coords(object, &area);
        lv_obj_get_coords(lv_obj_get_parent(object), &parent);
        const auto *font = lv_obj_get_style_text_font(object, LV_PART_MAIN);
        const auto mode = lv_label_get_long_mode(object);
        const bool wraps = mode == LV_LABEL_LONG_MODE_WRAP;
        const int w = lv_obj_get_content_width(object), h = lv_obj_get_content_height(object);
        if (text && *text && lv_obj_get_style_width(object, LV_PART_MAIN) != LV_SIZE_CONTENT) {
            const auto size = ui::TextFit::measure(text, font, wraps ? w : LV_COORD_MAX);
            if (size.x > w || (wraps && size.y > h)) {
                const bool dots = mode == LV_LABEL_LONG_MODE_DOTS;
                findings.push_back({language, screen, "label", dots ? "ellipsis" : "clipped", text, w, int(size.x)});
                clipped += !dots;
            }
        }
        const bool outside = area.x1 < 0 || area.y1 < 0 || area.x2 >= 320 || area.y2 >= 240;
        const bool escapes = !lv_obj_is_overflow_visible(lv_obj_get_parent(object)) &&
                             (area.x1 < parent.x1 || area.y1 < parent.y1 || area.x2 > parent.x2 || area.y2 > parent.y2);
        if (outside || escapes) {
            findings.push_back({language, screen, "label", outside ? "outside screen" : "outside parent", text ? text : "", 0, 0});
            ++clipped;
        }
    }
    for (unsigned i = 0; i < lv_obj_get_child_count(object); ++i) labels(lv_obj_get_child(object, int32_t(i)));
}
void begin(const char *name) {
    screen = name;
    ui::TextDiagnostics::screen(name);
}
void shot(lv_display_t *display) {
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(display);
    labels(lv_screen_active());
    labels(lv_layer_top());
    if (screenshots) bmp(directory + "/" + language + "-" + screen + ".bmp");
}
// The translated GEN note must stay above the graticule even when the plot is square.
bool spectrumNote(ApplicationView &view, const char *expected) {
    auto *wave = view.element(ElementId::Waveform);
    const auto area = view.waveform().plotArea();
    const auto &model = view.waveform().model();
    if (!model.hasFrame() || !model.spectrum().valid || model.viewport().width != lv_area_get_width(&area) ||
        model.viewport().height != lv_area_get_height(&area)) return false;
    for (unsigned i = 0; i < lv_obj_get_child_count(wave); ++i) {
        auto *child = lv_obj_get_child(wave, int32_t(i));
        if (!visible(child) || !lv_obj_check_type(child, &lv_label_class) ||
            std::strcmp(lv_label_get_text(child), expected)) continue;
        lv_area_t note;
        lv_obj_get_coords(child, &note);
        return note.y1 == area.y1 && note.y2 <= area.y2 && note.x1 >= area.x1 && note.x2 <= area.x2 &&
               ui::TextFit::width(expected, lv_obj_get_style_text_font(child, LV_PART_MAIN)) <= lv_obj_get_content_width(child);
    }
    return false;
}
std::string cell(const char *text) {
    std::string out;
    for (const char *p = text; *p; ++p) out += *p == '\n' ? "\\n" : *p == '\t' ? "\\t" : std::string(1, *p);
    return out;
}
bool trendOverloads() {
    dmm::History history;
    history.push(1000, 1000000);
    history.overload(1300000);
    history.overload(1600000);
    history.push(3000, 1620000);
    const auto check = [&](bool expectEmptyGap) {
        bool emptyGap = false, mixed = false, low = false, high = false;
        for (unsigned i = 0; i < dmm::History::Columns; ++i) {
            dmm::History::Column column;
            if (!history.column(i, 1620000, column)) continue;
            if (column.empty()) {
                emptyGap |= column.overload;
                continue;
            }
            if (column.minimum < 1000 || column.maximum > 3000) return false;
            low |= column.minimum == 1000;
            high |= column.maximum == 3000;
            mixed |= column.overload;
        }
        return low && high && mixed && emptyGap == expectEmptyGap;
    };
    return check(true) &&
        history.span(dmm::History::DefaultSpan - 1) && check(true) &&
        history.span(dmm::History::DefaultSpan + 1) && check(false);
}
} // namespace

int main(int argc, char **argv) {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    if (argc < 2) return 2;
    directory = argv[1];
    screenshots = argc > 2 && !std::strcmp(argv[2], "--screenshots");
    lv_init();
    auto *display = lv_display_create(320, 240);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display, screens[0], screens[1], sizeof screens[0], LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(display, flush);
    if (!menuGlyphs(display)) {
        std::puts("Menu rows clip tall glyphs");
        return 1;
    }
    if (!trendOverloads()) {
        std::puts("DMM trend overload and span changes FAILED");
        return 1;
    }
    if (!gridGeometry()) { std::puts("NET plot units, clipping precedence or elapsed time FAILED"); return 1; }
    std::printf("GridView object: %zu bytes; no signal/history arrays in UI\n", sizeof(ui::GridView));
    const auto theme = Theme::defaults();
    ApplicationView view;

    // A record: CH1 a sine, CH2 a square; the Bode sweep's points; decoded UART bytes.
    constexpr unsigned Samples = 4096; // At least the FFT's 2048 points.
    static uint16_t samples[Samples];
    for (unsigned i = 0; i < Samples; ++i)
        samples[i] = uint8_t(35 + std::lround(40 * std::sin(i * 32 * 3.141592653589793 / Samples))) |
                     uint16_t(uint8_t(i % 256 < 128 ? -35 : -75)) << 8;
    scope::FrameMetadata metadata;
    metadata.samples = metadata.ring = Samples;
    metadata.samplesPerSecond = {2048000, 1};
    metadata.timebaseNs = 200000;
    metadata.sequence = 1;
    metadata.triggered = true;
    metadata.layout = scope::Layout::Linear;
    for (auto &channel : metadata.channels) { channel.enabled = channel.calibrated = true; channel.voltsPerCode = .01; channel.millivoltsPerDivision = 500; }
    const uint16_t *banks[] = {samples, nullptr, nullptr, nullptr};
    const scope::FrameView frame(metadata, banks, Samples);
    static scope::BodePoint points[21];
    for (unsigned i = 0; i < 21; ++i) {
        points[i].frequencyHz = float(10 * std::pow(10, i / 5.0)); points[i].gainDb = float(-.5 * i); points[i].phaseDeg = float(-4.0 * i);
        points[i].ch1Vpp = 1; points[i].range[0] = points[i].range[1] = 5; points[i].flags = 0; // Measured.
    }
    auto sets = std::make_unique<decoding::ResultSets>();
    auto &built = sets->building();
    built.reset({}, 1, decoding::Protocol::Uart);
    built.samplesPerSecond = {1000000, 1}; built.samples = built.processed = 1000; built.status = decoding::DecodeStatus::Done;
    for (unsigned i = 0; i < 8; ++i) {
        decoding::DecodeEvent e; e.first = i * 100; e.last = e.first + 90; e.kind = decoding::protocols::UartData;
        e.format = decoding::DecodeEvent::Bytes; e.payload = built.reserve(1); e.count = 1; *built.pool(e.payload) = uint8_t('A' + i);
        built.append(e);
    }
    sets->publish();

    { // The gate sees what it gates: a notice too long for the screen is a critical overflow.
        view.build(theme);
        std::string flood;
        while (flood.size() < 1500) flood += "Calibration unavailable, approximate defaults in use. ";
        ui::TextDiagnostics::clear();
        view.notify(Tooltip::Critical, flood.c_str(), lv_tick_get());
        bool seen = false;
        for (unsigned i = 0; i < ui::TextDiagnostics::count(); ++i)
            seen |= ui::TextDiagnostics::at(i).critical && ui::TextDiagnostics::at(i).outcome == ui::TextChoice::Outcome::Overflow;
        if (!seen) { std::puts("gate self-test FAILED: an overflowing notice was not reported"); return 1; }
        view.service(lv_tick_get() + 10000);
    }
    { // Auto HD/Peak (GitHub #215): a clean Single after a noisy RUN is decided alone, graded or not, and
      // a graded one still adds to the density before the history freezes.
        static uint16_t glitch[Samples], clean[Samples];
        for (unsigned i = 35; i < Samples; i += 73) glitch[i] = 70;
        const uint16_t *noisyBanks[] = {glitch, nullptr, nullptr, nullptr}, *cleanBanks[] = {clean, nullptr, nullptr, nullptr};
        auto single = metadata;
        single.channels[1].enabled = false;
        for (const auto grade : {plot::Grade::Off, plot::Grade::Mono}) {
            view.build(theme);
            view.measurement(ApplicationState{});
            auto options = view.waveform().options();
            options.reduction = plot::Reduction::Adaptive;
            options.channels[0].grade = grade;
            const auto &model = view.waveform().model();
            single.sequence = 1;
            const bool configured = view.waveform().configure(options);
            view.capture(scope::FrameView(single, noisyBanks, Samples), false, 0, DataStatus::Ok);
            const bool peakInRun = configured && model.hasFrame() && !model.effectiveMean(0);
            const unsigned density = model.storage().persistence.peak(0);
            single.sequence = 2;
            const scope::FrameView held(single, cleanBanks, Samples);
            view.capture(held, true, 0, DataStatus::Ok);
            const bool decided = model.metadata().sequence == 2 && model.effectiveMean(0);
            const unsigned heldDensity = model.storage().persistence.peak(0);
            const bool counted = grade == plot::Grade::Off || (density && heldDensity > density);
            const auto projections = model.statistics().projections;
            view.waveform().configure(options); // Force a projection of the same held record.
            view.capture(held, true, 0, DataStatus::Ok);
            const bool repainted = model.statistics().projections > projections &&
                                   model.effectiveMean(0) && model.storage().persistence.peak(0) == heldDensity;
            if (!peakInRun || !decided || !counted || !repainted) {
                std::printf("Auto HD/Peak Single (grade %s) FAILED: aPk in RUN %d, aHD in HOLD %d, density accumulated %d, repaint %d\n",
                            grade == plot::Grade::Off ? "Off" : "Mono", peakInRun, decided, counted, repainted);
                return 1;
            }
        }
        std::puts("Auto HD/Peak: a clean Single after a noisy RUN shows aHD, graded and not, after a repaint too");
    }
    auto *report = std::fopen((directory + "/report.tsv").c_str(), "w");
    if (!report) return 2;
    std::fprintf(report, "language\tscreen\tcomponent\toutcome\tcritical\tbox_w\ttext_w\ttext\n");
    unsigned failed = 0;
    for (unsigned l = 0; l < i18n::languageCount(); ++l) {
        i18n::select(uint8_t(l));
        language = i18n::code(uint8_t(l));
        ui::TextDiagnostics::clear();
        i18n::resetTruncations();
        findings.clear();
        clipped = 0;
        const auto fresh = [&] { view.build(theme); view.battery({4, true, false, false, false}); };
        ApplicationState state;
        // Scope: the record, its Trigger panel, the FFT.
        fresh();
        begin("scope");
        view.measurement(state);
        view.capture(frame, false, 0, DataStatus::Ok);
        view.generatorActive(true);
        shot(display);
        begin("scope-trigger");
        ui::TriggerEditor trigger;
        trigger.calibration(metadata);
        view.properties(trigger, 0);
        shot(display);
        fresh();
        view.measurement(state);
        auto options = view.waveform().options();
        generator::Snapshot fftOutput;
        fftOutput.enabled = true;
        fftOutput.applied.actualHz = {1000, 1};
        for (const auto mode : {plot::Mode::Spectrum, plot::Mode::SpectrumOverlay}) {
            options.mode = plot::Mode::Time;
            options.squareGrid = mode == plot::Mode::SpectrumOverlay;
            options.cursors.voltage = mode == plot::Mode::Spectrum;
            view.waveform().configure(options);
            view.capture(frame, true, 0, DataStatus::Ok);
            const auto area = view.waveform().plotArea();
            options.mode = mode;
            view.waveform().configure(options);
            view.capture(frame, true, 0, DataStatus::Ok);
            for (const auto shape : {generator::Shape::Sine, generator::Shape::PositiveSine}) {
                fftOutput.requested.shape = shape;
                const bool halved = shape == generator::Shape::PositiveSine;
                if (mode == plot::Mode::Spectrum) begin(halved ? "scope-fft-gen-long" : "scope-fft-gen");
                else begin(halved ? "scope-ytfft-gen-long" : "scope-ytfft-gen");
                view.scopeGenerator(fftOutput, halved);
                shot(display);
                const auto shown = view.waveform().plotArea();
                if (shown.x1 != area.x1 || shown.x2 != area.x2 || shown.y1 != area.y1 || shown.y2 != area.y2) {
                    std::printf("%s %s FAILED: FFT and Y-T graticules differ\n", language.c_str(), screen.c_str());
                    return 1;
                }
                const auto *shapeName = tr(generator::ShapeTexts[unsigned(shape)]);
                char expected[96];
                if (halved) i18n::format<TextId::GeneratorNoteHalved>(expected, sizeof expected, shapeName, "1kHz");
                else i18n::format<TextId::GeneratorNoteShape>(expected, sizeof expected, shapeName, "1kHz");
                if (!spectrumNote(view, expected)) {
                    std::printf("%s %s FAILED: expected a complete GEN note at the top of the plot: %s\n",
                                language.c_str(), screen.c_str(), expected);
                    return 1;
                }
            }
            fftOutput.enabled = false;
            view.scopeGenerator(fftOutput, false);
            const auto hidden = view.waveform().plotArea();
            if (*view.waveform().note() || hidden.x1 != area.x1 || hidden.x2 != area.x2 ||
                hidden.y1 != area.y1 || hidden.y2 != area.y2) {
                std::printf("%s %s FAILED: hiding GEN changed the plot or left its note visible\n", language.c_str(), screen.c_str());
                return 1;
            }
            fftOutput.enabled = true;
        }
        // The square Y-T+FFT plot above the decoder table uses the same columns as Y-T.
        begin("scope-ytfft-gen-decoder");
        view.decoder(true, decoding::View::Split);
        options.spectrum.window = scope::SpectrumWindow::Blackman;
        view.waveform().configure(options);
        view.capture(frame, true, 0, DataStatus::Ok);
        view.scopeGenerator(fftOutput, true);
        shot(display);
        char splitNote[96];
        const char *shapeName = tr(TextId::ShapePositiveSine);
        const int room = view.waveform().noteRoom();
        i18n::format<TextId::GeneratorNoteHalved>(splitNote, sizeof splitNote, shapeName, "1kHz");
        if (ui::Elements::textWidth(splitNote, 12) > room)
            i18n::format<TextId::GeneratorNoteShape>(splitNote, sizeof splitNote, shapeName, "1kHz");
        if (ui::Elements::textWidth(splitNote, 12) > room)
            i18n::format<TextId::GeneratorNote>(splitNote, sizeof splitNote, "1kHz");
        if (!spectrumNote(view, splitNote) || view.waveform().model().viewport().width != 181) {
            std::printf("%s %s FAILED: square split plot or GEN note\n", language.c_str(), screen.c_str());
            return 1;
        }
        begin("scope-ytfft-unavailable");
        auto shortRecord = metadata;
        shortRecord.samples = shortRecord.ring = 512;
        ++shortRecord.sequence;
        view.capture(scope::FrameView(shortRecord, banks, Samples), true, 0, DataStatus::Ok);
        if (!view.waveform().model().hasFrame() || view.waveform().model().spectrum().valid) {
            std::printf("%s %s FAILED: expected a held record too short for FFT\n", language.c_str(), screen.c_str());
            return 1;
        }
        shot(display);
        view.decoder(false, decoding::View::Split);
        // The decoder over the record: its table and strip, then its panel.
        fresh();
        begin("decoder");
        view.measurement(state);
        view.capture(frame, false, 0, DataStatus::Ok);
        view.decoder(true, decoding::View::Split);
        view.capture(frame, false, 0, DataStatus::Ok); // Drawn in the split's plot.
        ui::DecodeTable::Content table;
        table.set = sets->published(); table.sets = sets.get(); table.revision = sets->revision(); table.selected = 3;
        view.decoderResults(table, "DONE 8 ev", nullptr);
        shot(display);
        begin("decoder-panel");
        view.properties(ui::DecoderProperties(), 0);
        shot(display);
        view.decoder(false, decoding::View::Split);
        // The DMM: digital, then the analog dial.
        fresh();
        begin("dmm");
        state.mode = MeasurementMode::Multimeter;
        view.measurement(state);
        dmm::Result result;
        result.kind = dmm::Kind::Dc; result.range = dmm::RangeMode::Auto;
        result.primary = {-12.345, Quantity::Voltage, DataStatus::Ok};
        std::strcpy(result.mainText, "-12.345"); result.rawMagnitude = 12345; result.decimals = 3; std::strcpy(result.unit, "V");
        dmm::Statistics statistics;
        statistics.push({-12.348, Quantity::Voltage, DataStatus::Ok});
        statistics.push(result.primary);
        view.multimeter(result, false, DataStatus::Ok, &statistics);
        view.multimeterStatus(result, false, DataStatus::Ok);
        shot(display);
        begin("dmm-analog");
        view.multimeter(result, false, DataStatus::Ok, ui::MeterContext{&statistics, nullptr, nullptr, 3, true, 0, 0});
        shot(display);
        begin("dmm-trend");
        dmm::History trend;
        const auto interval = trend.spanUs() / dmm::History::Columns;
        for (unsigned c = 0; c < dmm::History::Columns; ++c) {
            const auto time = c * interval;
            if (c >= 102 && c < 138) trend.overload(time);
            else trend.push(12000 + 1800 * std::sin(c * .07), time);
        }
        result.kind = dmm::Kind::Resistance;
        result.primary = {10600, Quantity::Resistance, DataStatus::Ok};
        std::strcpy(result.mainText, "10.600"); result.rawMagnitude = 10600; std::strcpy(result.unit, "kOhm");
        ui::MeterContext trendContext;
        trendContext.history = &trend;
        trendContext.display = 2;
        trendContext.nowUs = trend.spanUs() - interval;
        view.multimeter(result, false, DataStatus::Ok, trendContext);
        shot(display);
        lv_font_glyph_dsc_t omega{};
        if (!lv_font_get_glyph_dsc(ui::Elements::font(12), &omega, U'Ω', 0) || !omega.resolved_font) {
            std::printf("%s: Ω is missing from the DMM trend font\n", language.c_str());
            ++failed;
        }
        // Thermocouple type selection and the out-of-range junction on both source paths.
        const dmm::TemperatureSettings junction{-100, false, dmm::JunctionSource::Manual, dmm::ThermocoupleType::B};
        ui::MeterProperties meter(result);
        meter.temperature(junction);
        begin("dmm-thermocouple");
        view.properties(meter, ui::MeterProperties::ThermocoupleType);
        shot(display);
        begin("dmm-thermocouple-manual");
        view.properties(meter, ui::MeterProperties::ColdJunction);
        shot(display);
        auto automatic = junction;
        automatic.source = dmm::JunctionSource::McuLive;
        meter.temperature(automatic).mcuJunction(-100);
        begin("dmm-thermocouple-mcu");
        view.properties(meter, ui::MeterProperties::JunctionSource);
        shot(display);
        begin("dmm-thermocouple-warning");
        char warning[96];
        i18n::format<TextId::MsgTypeJunction>(warning, sizeof warning, "B", i18n::Integer(0), i18n::Integer(100));
        view.notify(Tooltip::Usage, warning, lv_tick_get());
        shot(display);
        view.service(lv_tick_get() + 10000);
        // The generator and its Wave panel.
        fresh();
        begin("generator");
        state.mode = MeasurementMode::Generator;
        view.measurement(state);
        generator::Snapshot output;
        output.status = DataStatus::Ok; output.applied.actualHz = {1000, 1};
        view.generator(output);
        shot(display);
        begin("generator-wave");
        ui::GeneratorEditor wave;
        wave.begin(output.requested, true);
        view.properties(wave, 0);
        shot(display);
        // Bode: the plot, its results, its table.
        fresh();
        state.mode = MeasurementMode::Oscilloscope;
        view.measurement(state);
        ui::BodeViewData bode;
        bode.points = points; bode.count = bode.measured = 21; bode.cursor.point = 7;
        bode.markers.total = 21; bode.markers.lower = bode.markers.upper = bode.markers.phase0 = bode.markers.phase180 = 21;
        bode.status = "--"; bode.startHz = 10; bode.stopHz = 100000;
        begin("bode");
        view.bodePlot(bode);
        shot(display);
        begin("bode-results");
        bode.results = true; view.bodePlot(bode);
        shot(display);
        begin("bode-table");
        bode.results = false; bode.cursor.table = true; view.bodePlot(bode);
        shot(display);
        view.bode().hide();
        // NET scanner: actual LVGL rendering of all metrics, an hour with gaps,
        // history/log-full details and invalid residual-voltage measurements.
        fresh(); view.measurement(state);
        lv_mem_monitor_t gridBaseline{}; lv_mem_monitor(&gridBaseline);
        std::printf("%s before NET session: free=%zu largest=%zu peak-used=%zu bytes\n",
                    language.c_str(), gridBaseline.free_size, gridBaseline.free_biggest_size, gridBaseline.max_used);
        void *gridHeapLimit = lv_malloc(gridBaseline.free_biggest_size - 512);
        if (!gridHeapLimit || view.gridPlot(ui::GridViewData{}) || view.gridData()) {
            std::puts("NET must reject insufficient root/style heap without retaining a view"); return 1;
        }
        lv_free(gridHeapLimit);
        // The real controller allocates GridSession from this same 60 KiB LVGL
        // heap (its static assertion caps it below 14 kB). Reserve that upper
        // bound here while drawing, including transient label allocations.
        void *gridSessionReserve = lv_malloc(14000);
        if (!gridSessionReserve) { std::puts("NET session heap reservation failed"); return 1; }
        scope::GridResult gridResult;
        gridResult.valid = true; gridResult.rmsVolts = 230.12; gridResult.fundamentalHz = 49.998;
        gridResult.durationSeconds = 20; gridResult.binHz = .05; gridResult.resolutionHz = .075;
        gridResult.flags = scope::GridResult::TimingUnverified;
        float gridSpectra[scope::GridResult::SpectrumBins * 3];
        for (unsigned m = 0; m < 3; ++m) {
            gridResult.bandRms[m] = .123f; gridResult.peakHz[m] = 3.5f;
            for (unsigned b = 0; b < scope::GridResult::SpectrumBins; ++b) {
                const double hz = b * 10.0 / (scope::GridResult::SpectrumBins - 1);
                gridSpectra[m * scope::GridResult::SpectrumBins + b] = float(.00005 + .25 * std::exp(-std::pow((hz - 3.5) / .1, 2)));
            }
        }
        ui::GridViewData grid;
        grid.result = &gridResult; grid.spectra = gridSpectra; grid.running = grid.logging = true;
        grid.elapsedSeconds = 3600; grid.remainingSeconds = 0; grid.coveragePercent = 91.2f;
        grid.history = gridHistory; grid.historyCount = 180; grid.historyCursor = 125;
        grid.logStatus = "NET0001.CSV";
        ui::SoftKeys gridKeys;
        gridKeys.keys[0] = {"Stop", "1h NET", true};
        gridKeys.keys[1] = {"Metric", "AM / FM / V", true};
        gridKeys.keys[2] = {"View", "FFT/1h/Log", true};
        gridKeys.keys[3] = {"Exit", "Restore scope", true};
        view.softKeys(&gridKeys);
        for (unsigned m = 0; m < 3; ++m) {
            grid.metric = scope::GridMetric(m);
            begin(m == 0 ? "net-am" : m == 1 ? "net-fm" : "net-residual");
            if (!view.gridPlot(grid)) { std::puts("NET view allocation failed"); return 1; }
            shot(display);
        }
        begin("net-trend"); grid.page = ui::GridPage::Trend; view.gridPlot(grid); shot(display);
        const uint16_t gridInk = uint16_t(((theme.channel2 >> 19) & 31) << 11 |
            ((theme.channel2 >> 10) & 63) << 5 | ((theme.channel2 >> 3) & 31));
        unsigned tracePixels = 0, gapPixels = 0;
        for (int y = ui::GridView::Top + ui::GridView::PlotTop; y < ui::GridView::Top + ui::GridView::PlotBottom - 3; ++y)
            for (int x = ui::GridView::Left + 1; x < ui::GridView::Right; ++x)
                if (front[y * 320 + x] == gridInk) { ++tracePixels; if (x == 182) ++gapPixels; }
        if (!tracePixels || gapPixels) { std::puts("NET hour trend must draw data and leave invalid intervals empty"); return 1; }
        begin("net-history"); grid.page = ui::GridPage::History; grid.logFull = true; view.gridPlot(grid); shot(display);
        begin("net-gap"); grid.historyCursor = 92; view.gridPlot(grid); shot(display);
        begin("net-ac-invalid"); grid.page = ui::GridPage::Spectrum;
        gridResult.flags |= scope::GridResult::AcCoupled;
        for (unsigned b = 0; b < scope::GridResult::SpectrumBins; ++b) gridSpectra[2 * scope::GridResult::SpectrumBins + b] = NAN;
        gridResult.bandRms[2] = NAN; view.gridPlot(grid); shot(display);
        begin("net-stopped"); grid.running = false; grid.status = "Restoring original scope settings; retrying";
        gridKeys.keys[0] = {"Start", "1h NET", false}; view.softKeys(&gridKeys);
        view.gridPlot(grid); shot(display);
        begin("net-waiting"); grid.result = nullptr; grid.spectra = nullptr;
        grid.status = "F1 starts 1h; use an isolated, rated mains probe"; view.gridPlot(grid); shot(display);
        lv_mem_monitor_t gridMemory{}; lv_mem_monitor(&gridMemory);
        std::printf("%s NET + 14k session reserve: free=%zu largest=%zu peak-used=%zu bytes\n",
                    language.c_str(), gridMemory.free_size, gridMemory.free_biggest_size, gridMemory.max_used);
        view.gridHide();
        begin("net-menu"); view.properties(ui::ScopeActions{}, ui::ScopeActions::GridScanner); shot(display);
        view.measurement(state);
        if (view.gridData()) { std::puts("NET view not released on measurement return"); return 1; }
        lv_free(gridSessionReserve);
        // A notice of several lines over the Scope.
        fresh();
        begin("notice");
        view.measurement(state);
        char longer[512];
        std::snprintf(longer, sizeof longer, "%s %s", tr(TextId::MsgFactoryCalibrationUnavailableDefaults),
                      tr(TextId::MsgBadSettingsArchivedBackupCopyRestored));
        view.notify(Tooltip::Critical, longer, lv_tick_get());
        shot(display);
        view.service(lv_tick_get() + 10000);

        unsigned critical = 0;
        for (unsigned i = 0; i < ui::TextDiagnostics::count(); ++i) {
            const auto &r = ui::TextDiagnostics::at(i);
            const char *outcome = r.outcome == ui::TextChoice::Outcome::Overflow ? "overflow" : "ellipsis";
            std::fprintf(report, "%s\t%s\t%s\t%s\t%d\t%d\t%d\t%s\n", language.c_str(), r.screen, r.component, outcome, int(r.critical),
                         r.boxWidth, r.width, cell(r.text).c_str());
            critical += r.critical && r.outcome == ui::TextChoice::Outcome::Overflow;
        }
        for (const auto &f : findings)
            std::fprintf(report, "%s\t%s\t%s\t%s\t-\t%d\t%d\t%s\n", f.language.c_str(), f.screen.c_str(), f.component.c_str(), f.reason.c_str(),
                         f.boxWidth, f.width, cell(f.text.c_str()).c_str());
        const unsigned shortened = i18n::truncations();
        for (unsigned i = 0; i < shortened && i < i18n::TruncationCapacity; ++i)
            std::fprintf(report, "%s\t-\tbuffer\tshortened\t-\t%zu\t-\t%s\n", language.c_str(), i18n::truncation(i).capacity,
                         cell(i18n::truncation(i).pattern).c_str());
        const bool ok = !critical && !clipped && !shortened;
        std::printf("%-6s %s: %u fitting reports (%u critical overflow), %u labels clipped or outside, %u texts shortened\n",
                    language.c_str(), ok ? "passed" : "FAILED", ui::TextDiagnostics::count(), critical, clipped, shortened);
        failed += !ok;
    }
    std::fclose(report);
    std::printf("Main screens (Scope, FFT, Trigger, decoder, DMM, generator, Bode, notice) in %u languages: %s; findings in %s/report.tsv\n",
                i18n::languageCount(), failed ? "FAILED" : "passed", directory.c_str());
    return failed ? 1 : 0;
}
