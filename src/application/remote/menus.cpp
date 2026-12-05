// Menus over SCPI (GitHub #333, docs/SCPI_DESKTOP.md): a host reads a menu's row by its token and sets it
// through the menu's own list (MenuRows: the list's choose()/setNumber(), checked as the keys check it)
// and the panel's own apply path, never through key presses. Reads build the list on the stack from what
// is in force and leave an open panel alone; a write first ends that panel's edit in progress, and the
// panel then shows what was taken, on the row it was on.
#include "openosc/application/controller.hpp"
#include "openosc/application/menu_rows.hpp"
#include "openosc/ui/editors/scope_actions.hpp"
#include <cstdlib>
#include <cstring>
#include <strings.h>

namespace openosc {
namespace {
using Token = MenuRows::Token;
using Outcome = MenuRows::Outcome;
using Controls = plot::Controls;
constexpr Token DisplayTokens[] = {
    {"VIEW", Controls::View}, {"TRACESTYLE", Controls::TraceStyle}, {"GRID", Controls::GridStyle},
    {"GRIDBRIGHTNESS", Controls::GridBrightness}, {"SQUAREGRID", Controls::SquareGrid}, {"PERSISTENCE", Controls::Persistence},
    {"AVERAGE", Controls::Average}, {"PEAKHOLD", Controls::PeakHold}, {"GLOW", Controls::Glow}, {"ZOOM", Controls::Zoom},
    {"PAN", Controls::Pan}, {"CENTERTRIGGER", Controls::CenterTrigger}, {"CLEAR", Controls::Clear},
    {"CURSORCHANNEL", Controls::Channel}, {"TIMECURSORS", Controls::TimeCursors}, {"VOLTAGECURSORS", Controls::VoltageCursors},
    {"CURSORAX", Controls::CursorAX}, {"CURSORBX", Controls::CursorBX}, {"CURSORAY", Controls::CursorAY}, {"CURSORBY", Controls::CursorBY},
    {"MATH", Controls::MathTrace}, {"MATHCOUPLING", Controls::MathCoupling}, {"REDUCTION", Controls::SampleReduction},
    {"INTERPOLATION", Controls::TraceInterpolation}, {"FFTSOURCE", Controls::FftSource}, {"FFTWINDOW", Controls::FftWindow},
    {"FFTSCALE", Controls::FftScale}, {"FFTDC", Controls::FftDc}, {"FFTFULLRATE", Controls::FftFullRate},
    {"FFTAVERAGE", Controls::FftAverages}, {"COUNTERSOURCE", Controls::CounterSource}, {"COUNTERAVERAGE", Controls::CounterAverage},
    {"COUNTERPPM", Controls::CounterPpm}, {"COUNTERESTIMATE", Controls::CounterEstimate}, {"COUNTERTIMED", Controls::CounterTimed},
    {"COUNTERDECIMALS", Controls::CounterDecimals}};
// A channel's own rows: the token and the input's number (VISIBLE2: CH2's input, also with Swap CH1/CH2).
constexpr Token DisplayChannelTokens[] = {
    {"VISIBLE", Controls::Visible}, {"INVERT", Controls::Invert}, {"GAIN", Controls::Gain}, {"POSITION", Controls::Position},
    {"REFERENCE", Controls::Reference}};
using ChannelRow = ui::ChannelEditor::Row;
constexpr Token ChannelTokens[] = {
    {"ENABLED", ChannelRow::Enabled}, {"COUPLING", ChannelRow::Coupling}, {"PROBE", ChannelRow::Probe}, {"SCALE", ChannelRow::Scale},
    {"INVERT", ChannelRow::Invert}, {"BRIGHTNESS", ChannelRow::TraceBrightness}, {"DENSITY", ChannelRow::Density},
    {"DENSITYCOLOR", ChannelRow::DensityDetail}};
using AcquisitionRow = ui::AcquisitionEditor::Row;
constexpr Token AcquisitionTokens[] = {
    {"TIMEBASE", AcquisitionRow::Timebase}, {"MEMORY", AcquisitionRow::Memory}, {"CAPTURED", AcquisitionRow::Captured},
    {"RATE", AcquisitionRow::Rate}, {"ROLLING", AcquisitionRow::Rolling}, {"DEEPMEMORY", AcquisitionRow::DeepMemory}};
using MeasurementRow = ui::MeasurementEditor;
constexpr Token MeasurementTokens[] = {{"BASIS", MeasurementRow::BasisRow}, {"SHORTWINDOW", MeasurementRow::ShortWindowRow}};
using MeterRow = ui::MeterProperties::Row;
constexpr Token MeterTokens[] = {
    {"RANGE", MeterRow::Range}, {"DISPLAY", MeterRow::Display}, {"COLORS", MeterRow::Colors}, {"DIGITS", MeterRow::Digits},
    {"STATISTICS", MeterRow::Statistics}, {"BARGRAPH", MeterRow::BarGraph}, {"BARUNIT", MeterRow::BarUnit},
    {"RELATIVE", MeterRow::Relative}, {"RESETSTATISTICS", MeterRow::ResetStatistics}, {"LOGGING", MeterRow::Logging},
    {"THERMOCOUPLE", MeterRow::ThermocoupleType}, {"JUNCTION", MeterRow::JunctionSource}, {"COLDJUNCTION", MeterRow::ColdJunction},
    {"TEMPUNIT", MeterRow::TemperatureUnit}, {"SERIAL", MeterRow::SerialOutput}};
using LogRow = ui::MeterLogProperties::Row;
constexpr Token LogTokens[] = {
    {"LOGSTART", LogRow::Action}, {"LOGMODE", LogRow::Mode}, {"LOGINTERVAL", LogRow::Interval}, {"LOGDURATION", LogRow::Duration},
    {"LOGTHRESHOLD", LogRow::Threshold}, {"LOGESTIMATE", LogRow::Estimate}};
using LookRow = ui::MeterAppearanceProperties::Row;
constexpr Token LookTokens[] = {
    {"LOOKPRESET", LookRow::Preset}, {"LOOKBASE", LookRow::Base}, {"LOOKELEMENT", LookRow::Element}, {"LOOKCOLOR", LookRow::Color},
    {"LOOKRED", LookRow::Red}, {"LOOKGREEN", LookRow::Green}, {"LOOKBLUE", LookRow::Blue}, {"LOOKFONT", LookRow::Font},
    {"LOOKSTYLE", LookRow::Style}, {"LOOKRESETELEMENT", LookRow::ResetElement}, {"LOOKRESETALL", LookRow::ResetAll}};
using ColorRow = ui::ScopeAppearanceProperties::Row;
constexpr Token ColorTokens[] = {
    {"SCHEME", ColorRow::Scheme}, {"ELEMENT", ColorRow::Element}, {"COLOR", ColorRow::Source}, {"RED", ColorRow::Red},
    {"GREEN", ColorRow::Green}, {"BLUE", ColorRow::Blue}, {"RESETELEMENT", ColorRow::ResetElement}, {"RESETALL", ColorRow::ResetAll}};
using Action = ui::ScopeActions::Action;
constexpr Token AnalyzeTokens[] = {
    {"CENTERCHANNELS", Action::CenterChannels}, {"RESETPAN", Action::ResetPan}, {"TRIGGERMIDPOINT", Action::TriggerMidpoint},
    {"ARMSINGLE", Action::ArmSingle}, {"SAVECSV", Action::SaveCsvGz}, {"SAVERAW", Action::SaveRawGz}};
// A token's number after `prefix` (POS2, DIGITAL3, CH1M4's 1): 1..`last`, else 0.
unsigned numbered(const char *name, const char *prefix, unsigned last) {
    const size_t length = std::strlen(prefix);
    if (strncasecmp(name, prefix, length) || name[length] < '1' || name[length] > '9') return 0;
    char *end = nullptr;
    const unsigned long number = std::strtoul(name + length, &end, 10);
    return end && !*end && number <= last ? unsigned(number) : 0;
}
bool write(const MenuRequest &request) { return request.op == MenuRequest::Op::Write; }
} // namespace

bool ApplicationController::remoteBusy() const {
    return shutdown_ != Shutdown::None || bodeOwns() || gridOwns() || panel_ == Panel::Grid || data_.zeroBusy() || data_.interleaveMeasurement().active() || autoBusy() ||
           panel_ == Panel::GainMatch || panel_ == Panel::InterleaveMatch;
}
void ApplicationController::cancelPanelEdit(Panel panel, ui::PropertyList &list) {
    if (panel_ == panel && navigator_.mode() != ui::PropertyNavigator::Mode::Browse) navigator_.cancel(list);
}
int16_t ApplicationController::remoteMenu(scpi::Menu menu, const char *name, const MenuRequest &request, uint32_t now) {
    // The keys reach no other menu while the Bode panel is open, and none during a sweep or a calibration.
    // Headless (no display), a read still answers; a write has no panel or view to go through.
    if (write(request) && (!uiReady_ || remoteBusy() || (panel_ == Panel::Bode && menu != scpi::Menu::Bode))) return -221;
    switch (menu) {
    case scpi::Menu::Display: return remoteDisplay(name, request, now);
    case scpi::Menu::Channel1: case scpi::Menu::Channel2: case scpi::Menu::Acquisition: return remoteScopeEditor(menu, name, request, now);
    case scpi::Menu::Measurements: return remoteMeasurements(name, request, now);
    case scpi::Menu::Meter:
        if (MenuRows::find(name, LogTokens)) return remoteMeterLog(name, request, now);
        if (MenuRows::find(name, LookTokens)) return remoteMeterLook(name, request, now);
        return remoteMeter(name, request, now);
    case scpi::Menu::ScopeLayout:
        return remoteLayout(name, "POS", request, TextId::ScopeLayoutTitle, prefs_.scope.arrangement, scopeLayout_, Panel::ScopeLayout, now);
    case scpi::Menu::GeneratorLayout:
        return remoteLayout(name, "POS", request, TextId::GeneratorLayoutTitle, prefs_.generatorArrangement, generatorLayout_,
                            Panel::GeneratorLayout, now);
    case scpi::Menu::MeterLayout: return remoteMeterLayout(name, request, now);
    case scpi::Menu::ScopeColors: return remoteColors(name, request, now);
    case scpi::Menu::Bode: return remoteBodeSetup(name, request, now);
    case scpi::Menu::Analyze: break;
    }
    return -224;
}
int16_t ApplicationController::remoteAction(scpi::Menu menu, const char *name, const MenuRequest &request, uint32_t now) {
    if (menu == scpi::Menu::Bode) return uiReady_ ? remoteBodeAction(name, request, now) : -221; // Its panel and plot: none headless.
    const Token *token = menu == scpi::Menu::Analyze ? MenuRows::find(name, AnalyzeTokens) : nullptr;
    if (!token) return -224;
    if (!uiReady_ || remoteBusy() || panel_ == Panel::Bode || !data_.scopeEnabled()) return -221;
    return analyzeAction(token->row, now, &request) ? 0 : -221;
}
// DISPLAY's rows by their own numbering (plot::Controls::Row), each through DisplayProperties on its
// section as the panel shows it. A write runs on plotControls_ (applyDisplay's draft); the open panel
// keeps its section, list and channel.
int16_t ApplicationController::remoteDisplay(const char *name, const MenuRequest &request, uint32_t now) {
    const Token *token = MenuRows::find(name, DisplayTokens);
    unsigned input = selectedChannel_;
    if (!token) {
        const size_t length = std::strlen(name);
        char base[24];
        if (length < 2 || length >= sizeof base || (name[length - 1] != '1' && name[length - 1] != '2')) return -224;
        std::memcpy(base, name, length - 1); base[length - 1] = 0;
        token = MenuRows::find(base, DisplayChannelTokens);
        if (!token) return -224;
        input = unsigned(name[length - 1] - '1');
    }
    const bool own = write(request);
    if (own && panel_ == Panel::Display) {
        ui::DisplayProperties shown(plotControls_);
        cancelPanelEdit(Panel::Display, shown);
    }
    plot::Controls scratch;
    plot::Controls &controls = own ? plotControls_ : scratch;
    const auto group = plotControls_.group; const bool listing = plotControls_.listing;
    const unsigned selected = selectedChannel_;
    controls.options = view_.waveform().options();
    controls.view = view_.channelView();
    for (unsigned c = 0; c < 2; ++c) controls.enabled[c] = channelShown(c);
    controls.channel = input;
    controls.open(token->row);
    const unsigned index = controls.index(token->row);
    int16_t code = -224; // A row of no section (another build's): none.
    Outcome outcome = Outcome::None;
    if (!controls.listing && controls.row(index) == token->row) {
        ui::DisplayProperties list(controls);
        code = MenuRows::serve(list, index, request, outcome);
    }
    if (outcome != Outcome::None && !applyDisplay(token->row, now, &request)) code = -221;
    if (!own) return code;
    // The selection stays unless the row is the selection (the channel, the FFT source in FFT).
    const bool selects = token->row == Controls::Channel || token->row == Controls::FftSource;
    if (!selects) selectedChannel_ = selected;
    plotControls_.options = view_.waveform().options();
    plotControls_.channel = selectedChannel_;
    plotControls_.group = group; plotControls_.listing = listing;
    if (panel_ == Panel::Display) view_.properties(ui::DisplayProperties(plotControls_), navigator_);
    return code;
}
// CHAN<n>:CONT and ACQ:CONT: the Channel or Acquisition editor over the request in force, committed as its
// keys commit it (applyScopeEditor). The scale/position selection leaves a channel switched off.
int16_t ApplicationController::remoteScopeEditor(scpi::Menu menu, const char *name, const MenuRequest &request, uint32_t now) {
    const bool acquisition = menu == scpi::Menu::Acquisition;
    const Token *token = acquisition ? MenuRows::find(name, AcquisitionTokens) : MenuRows::find(name, ChannelTokens);
    if (!token) return -224;
    const Panel panel = acquisition ? Panel::Acquisition : Panel::Channel;
    ui::ScopeEditor &shown = acquisition ? static_cast<ui::ScopeEditor &>(acquisitionEditor_) : channelEditor_;
    if (write(request)) cancelPanelEdit(panel, shown);
    Outcome outcome;
    const auto serve = [&](ui::ScopeEditor &editor, unsigned channel) {
        editor.begin(data_.scopeRequest(), view_.waveform().options(), channel);
        return MenuRows::serve(editor, token->row, request, outcome);
    };
    // Each editor in its own scope: their frames share the stack.
    int16_t code;
    if (acquisition) {
        ui::AcquisitionEditor editor;
        editor.snapshot(view_.waveform().model().metadata());
        code = serve(editor, selectedChannel_);
        if (outcome != Outcome::None && !applyScopeEditor(editor, now, &request)) code = -221;
    } else {
        ui::ChannelEditor editor;
        editor.channelView(view_.channelView());
        code = serve(editor, menu == scpi::Menu::Channel2);
        if (outcome != Outcome::None && !applyScopeEditor(editor, now, &request)) code = -221;
    }
    if (outcome == Outcome::None) return code;
    if (!data_.scopeRequest().frontend.enabled[selectedChannel_]) selectedChannel_ ^= 1;
    if (panel_ == panel) {
        shown.begin(data_.scopeRequest(), view_.waveform().options(), shown.channel());
        view_.properties(shown, navigator_);
    }
    return code;
}
// MEAS:CONT: CH<n>M<k> is input n's slot k (as SCPI names inputs, also with Swap CH1/CH2), BASIS, SHORTWINDOW.
int16_t ApplicationController::remoteMeasurements(const char *name, const MenuRequest &request, uint32_t now) {
    constexpr unsigned Slots = ui::MeasurementEditor::PerChannel;
    unsigned row = 0;
    if (const Token *token = MenuRows::find(name, MeasurementTokens)) row = token->row;
    else {
        const bool named = !strncasecmp(name, "CH", 2) && (name[2] == '1' || name[2] == '2') && (name[3] == 'M' || name[3] == 'm');
        const unsigned k = named ? numbered(name + 3, "M", Slots) : 0;
        if (!k) return -224;
        row = view_.channelView().slot(unsigned(name[2] - '1')) * Slots + k - 1;
    }
    if (write(request)) cancelPanelEdit(Panel::Measurements, measurementEditor_);
    ui::MeasurementEditor editor;
    editor.begin(prefs_.scope.measurements, view_.channelView());
    Outcome outcome;
    const int16_t code = MenuRows::serve(editor, row, request, outcome);
    if (outcome == Outcome::None) return code;
    applyMeasurements(editor.selection(), now);
    if (panel_ == Panel::Measurements) {
        measurementEditor_.begin(prefs_.scope.measurements, view_.channelView());
        view_.properties(measurementEditor_, navigator_);
    }
    return code;
}
// SYST:DMM:CONT: the Measurement panel's rows, taken as the panel takes each (meterChanged).
int16_t ApplicationController::remoteMeter(const char *name, const MenuRequest &request, uint32_t now) {
    const Token *token = MenuRows::find(name, MeterTokens);
    if (!token) return -224;
    Outcome outcome;
    if (!write(request)) {
        auto editor = meterProperties();
        return MenuRows::serve(editor, token->row, request, outcome);
    }
    cancelPanelEdit(Panel::Meter, meterEditor_);
    meterEditor_ = meterProperties(); // meterChanged reads the row from here.
    int16_t code = MenuRows::serve(meterEditor_, token->row, request, outcome);
    if (outcome == Outcome::Action) data_.meter().resetStatistics(); // The one action row.
    else if (outcome == Outcome::Changed && !meterChanged(token->row, now)) code = -221;
    meterEditor_ = meterProperties();
    if (panel_ == Panel::Meter) view_.properties(meterEditor_, navigator_);
    return code;
}
// SYST:DMM:CONT LOG...: Session log's settings and its start/stop.
int16_t ApplicationController::remoteMeterLog(const char *name, const MenuRequest &request, uint32_t now) {
    const Token *token = MenuRows::find(name, LogTokens);
    if (write(request)) cancelPanelEdit(Panel::MeterLog, logEditor_);
    auto editor = meterLogProperties();
    Outcome outcome;
    int16_t code = MenuRows::serve(editor, token->row, request, outcome);
    if (outcome == Outcome::None) return code;
    if (outcome == Outcome::Changed) applyMeterLog(editor.settings(), now);
    else {
        const bool active = data_.meterSession().active();
        meterLogAction(now);
        if (!active && !data_.meterSession().recording()) code = -221; // Not started (said).
    }
    if (panel_ == Panel::MeterLog) { logEditor_ = meterLogProperties(); view_.properties(logEditor_, navigator_); }
    return code;
}
// SYST:DMM:CONT LOOK...: Appearance on the element it edits (LOOKELEMENT selects it, as on the panel).
int16_t ApplicationController::remoteMeterLook(const char *name, const MenuRequest &request, uint32_t now) {
    const Token *token = MenuRows::find(name, LookTokens);
    if (write(request)) cancelPanelEdit(Panel::MeterAppearance, appearanceEditor_);
    auto editor = meterAppearance();
    const auto row = LookRow(token->row);
    Outcome outcome;
    int16_t code = MenuRows::serve(editor, editor.index(row), request, outcome);
    if (outcome == Outcome::None) return code;
    if (outcome == Outcome::Action) editor.reset(row);
    applyMeterAppearance(editor, now);
    appearanceEditor_ = editor; // The element it edits next, also for the panel.
    if (panel_ == Panel::MeterAppearance) view_.properties(appearanceEditor_, navigator_);
    return code;
}
// SYST:DMM:LAY DIGITAL<n> and ANALOG<n>: either face's order, whichever shows.
int16_t ApplicationController::remoteMeterLayout(const char *name, const MenuRequest &request, uint32_t now) {
    if (numbered(name, "DIGITAL", BlockOrder<DigitalBlock>::Size))
        return remoteLayout(name, "DIGITAL", request, TextId::DigitalLayoutTitle, prefs_.meter.digitalArrangement, digitalLayout_,
                            meterLayoutAnalog_ ? Panel::None : Panel::MeterLayout, now);
    return remoteLayout(name, "ANALOG", request, TextId::AnalogLayoutTitle, prefs_.meter.analogArrangement, analogLayout_,
                        meterLayoutAnalog_ ? Panel::MeterLayout : Panel::None, now);
}
// A LAYOUT list's position <prefix><n>: the block there, placed as the panel places it (the others shift).
template<class Block> int16_t ApplicationController::remoteLayout(const char *name, const char *prefix, const MenuRequest &request, TextId title,
                                                                  BlockOrder<Block> &field, ui::ArrangementProperties<Block> &panel,
                                                                  Panel shown, uint32_t now) {
    const unsigned position = numbered(name, prefix, BlockOrder<Block>::Size);
    if (!position) return -224;
    if (write(request) && shown != Panel::None) cancelPanelEdit(shown, panel);
    ui::ArrangementProperties<Block> editor(title, field);
    Outcome outcome;
    const int16_t code = MenuRows::serve(editor, position - 1, request, outcome);
    if (outcome == Outcome::None) return code;
    keepLayout(editor.order(), field, now);
    if (shown != Panel::None && panel_ == shown) {
        panel = ui::ArrangementProperties<Block>(title, field);
        view_.properties(panel, navigator_);
    }
    return code;
}
// ANAL:COL: Scope colours on the element they edit (ELEMENT selects it, as on the panel).
int16_t ApplicationController::remoteColors(const char *name, const MenuRequest &request, uint32_t now) {
    const Token *token = MenuRows::find(name, ColorTokens);
    if (!token) return -224;
    if (write(request)) cancelPanelEdit(Panel::ScopeColors, colorsEditor_);
    ui::ScopeAppearanceProperties editor(activeTheme(), prefs_.scope.appearance, colorsEditor_.element());
    const auto row = ColorRow(token->row);
    Outcome outcome;
    const int16_t code = MenuRows::serve(editor, editor.index(row), request, outcome);
    if (outcome == Outcome::None) return code;
    if (outcome == Outcome::Action) editor.reset(row);
    applyScopeColors(editor.appearance(), now);
    colorsEditor_ = ui::ScopeAppearanceProperties(activeTheme(), prefs_.scope.appearance, editor.element());
    if (panel_ == Panel::ScopeColors) view_.properties(colorsEditor_, navigator_);
    return code;
}
} // namespace openosc
