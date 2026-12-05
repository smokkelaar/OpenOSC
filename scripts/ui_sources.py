"""The sources a host build of the instrument's views links (ApplicationView and its screens, panels,
components and the models they draw): scripts/test_ui_screens.py and any other host UI harness.
Paths are relative to the repository root."""
from pathlib import Path

# The translation runtime and its generated tables (scripts/i18n.py).
I18N = ["src/i18n/text.cpp", "src/i18n/utf8.cpp", "src/i18n/catalog.cpp"]

# The views and what they read: settings, records, measurements, the DMM and generator models.
COMMON = [*I18N, "src/settings/theme_defaults.cpp", "src/settings/meter_appearance.cpp", "src/settings/color_value.cpp",
          "src/settings/scope_appearance.cpp", "src/acquisition/frame.cpp", "src/acquisition/rolling.cpp",
          "src/data/decimal.cpp", "src/data/fixed_decimal.cpp", "src/data/units.cpp", "src/data/csv.cpp",
          "src/data/session_log.cpp", "src/data/trend_window.cpp", "src/ui/application_view.cpp", "src/ui/settings_view.cpp",
          "src/ui/property_panel.cpp", "src/ui/image_browser.cpp", "src/acquisition/analysis.cpp", "src/acquisition/trigger_settings.cpp",
          "src/acquisition/record_moments.cpp", "src/acquisition/record_readouts.cpp", "src/dsp/sample_moments.cpp",
          "src/acquisition/measurements.cpp", "src/acquisition/auto_setup.cpp", "src/acquisition/signal_band.cpp",
          "src/acquisition/tone_estimate.cpp", "src/acquisition/spectrum.cpp", "src/acquisition/spectrum_peak.cpp",
          "src/generator/waveform.cpp",
          "src/platform/timer_plan.cpp", "src/measurement/dmm/session.cpp", "src/measurement/dmm/hold.cpp",
          "src/measurement/dmm/statistics.cpp", "src/measurement/dmm/function.cpp", "src/measurement/dmm/key_command.cpp",
          "src/measurement/dmm/ranges.cpp", "src/measurement/dmm/decoder.cpp", "src/measurement/dmm/packet.cpp",
          "src/measurement/dmm/thermocouple.cpp"]


# The decoder's result sets (a harness that builds its own decoder links its own).
RESULTS = ["src/decode/result.cpp"]


def ui(root):
    """Every source of src/ui's view directories, and the acquisition, decoder and calibration code they use."""
    root = Path(root)
    sources = []
    for folder in ("scope", "components", "screens", "editors", "settings", "images"):
        sources += sorted((root / "src/ui" / folder).glob("*.cpp"))
    sources += ["src/acquisition/auto_setup_vertical.cpp", "src/acquisition/auto_setup_timing.cpp"]
    # The decoder's panel, table and strip (CAN frames read by CanFdView); its result sets: RESULTS.
    sources += ["src/decode/settings.cpp", "src/decode/table_text.cpp", "src/decode/protocols/can_fd_view.cpp",
                "src/decode/protocols/cp.cpp"]
    sources += ["src/calibration/zero_calibration.cpp", "src/calibration/zero_sampler.cpp", "src/calibration/zero_profile.cpp",
                "src/calibration/gain_calibration.cpp", "src/calibration/gain_profile.cpp", "src/calibration/channel_match.cpp",
                "src/calibration/scope_calibration.cpp", "src/calibration/scope_scale.cpp", "src/calibration/data.cpp",
                "src/calibration/pwm_profile.cpp", "src/calibration/interleave_profile.cpp"]
    return sources


def lvgl(root):
    """LVGL itself and the firmware's fonts (C)."""
    root = Path(root)
    return sorted((root / "vendor/lvgl/src").rglob("*.c")) + sorted((root / "src/ui/fonts").glob("*.c"))
