#pragma once
#include "openosc/ui/editors/property_list.hpp"
#include "openosc/ui/scope/options.hpp"
#include <cstdio>

namespace openosc::ui {
// ANALYZE: panels to open (Measurements, Display, Layout, Colors, Acquisition, Decoder), actions, and the cursor lines
// (a choice: Off, Time, Level, Time+Level), taken at once.
class ScopeActions final : public PropertyList {
public:
    // Bode: the frequency response analysis (GitHub #72), with either board's generator (ZT703S DAC, ZT706S module).
    // The waveform saves are the gzip ones only (GitHub #187); ScopeRecorder keeps its plain RAW and CSV formats.
    enum Action { Display, Measurements, Cursors, Layout, Colors, Acquisition, Decoder, ArmSingle,
                  SaveCsvGz, SaveRawGz, Spectrum, CenterChannels, ResetPan, TriggerMidpoint, Bode, GridScanner, All };
    static constexpr unsigned Count = All;
    explicit ScopeActions(const plot::Options &options = {}) : cursors_(options.cursors),
          spectrum_(options.mode == plot::Mode::Spectrum || options.mode == plot::Mode::SpectrumOverlay) {}
    const char *title() const override { return tr(TextId::AnalyzeTitle); }
    unsigned count() const override { return Count; }
    PropertyKind kind(unsigned row) const override {
        return row == Cursors ? PropertyKind::Choice : row == Measurements || row == Display || row == Layout || row == Colors || row == Acquisition || row == Decoder || row == GridScanner ? PropertyKind::Page : PropertyKind::Action;
    }
    TextId nameId(unsigned row) const override {
        using T = TextId;
        static constexpr T names[] = {T::AnalyzeDisplay, T::ShortcutMeasurements, T::AnalyzeCursors, T::AnalyzeLayout, T::AnalyzeColors,
            T::ShortcutAcquisition, T::AnalyzeDecoder, T::AnalyzeRearmSingle, T::AnalyzeSaveCsv, T::AnalyzeSaveRaw,
            T::AnalyzeSpectrum, T::AnalyzeCenterChannels, T::AnalyzeResetPan, T::AnalyzeTriggerMidpoint, T::AnalyzeBode, T::Count};
        static_assert(sizeof names / sizeof *names == Count);
        return row == Spectrum && spectrum_ ? T::AnalyzeSpectrumSettings : row < Count ? names[row] : T::Count;
    }
    void name(unsigned row, char *output, size_t capacity) const override {
        if (row == GridScanner) std::snprintf(output, capacity, "NET scanner");
        else PropertyList::name(row, output, capacity);
    }
    unsigned options(unsigned row) const override { return row == Cursors ? 4 : 0; }
    unsigned option(unsigned row) const override { return row == Cursors ? unsigned(cursors_.time) | unsigned(cursors_.voltage) << 1 : 0; }
    void optionName(unsigned row, unsigned index, char *output, size_t capacity) const override {
        if (row != Cursors) { if (capacity) output[0] = 0; return; }
        static constexpr TextId names[2][4] = {{TextId::Off, TextId::CursorTime, TextId::CursorLevel, TextId::CursorTimeLevel},
                                               {TextId::Off, TextId::CursorFrequency, TextId::CursorLevel, TextId::CursorFrequencyLevel}};
        i18n::copy(output, capacity, names[spectrum_][index & 3]);
    }
    bool choose(unsigned row, unsigned index) override {
        if (row != Cursors || index > 3) return false;
        cursors_.time = index & 1; cursors_.voltage = index & 2;
        return true;
    }
    const plot::CursorOptions &cursors() const { return cursors_; }
private:
    plot::CursorOptions cursors_;
    bool spectrum_ = false; // An FFT view: the Spectrum row opens its fields.
};
} // namespace openosc::ui
