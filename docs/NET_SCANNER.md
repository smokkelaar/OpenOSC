# Standalone NET scanner

Experimental diagnostic feature for the ZT703S. Open **ANALYZE → NET scanner**
in OSC mode. The scope provides **one hour** of standalone measurement,
spectrum, history and logging. For **a day of live monitoring**, use the Windows
NET scanner. It acquires raw scope samples and performs its own analysis and
logging; it does not run concurrently with the standalone scope session.
The interface is English; Dutch operating instructions accompany the firmware.

## Input and operation

Use a suitable isolated low-voltage representation of mains voltage. The DMM
terminals are not the input for this feature. **Do not connect a BNC cable
directly to 230 V.** See [input research and published limits](NET_INPUT_RESEARCH.md).
Development and automated tests use synthetic signals; they do not certify
the input hardware or establish mains accuracy.

1. In the ordinary scope view, select the input, set the physical probe ratio
   correctly and choose a vertical range that uses much of the ADC range without
   clipping. Centre the trace. Leave room for expected excursions.
2. Open ANALYZE → NET scanner. It retains the selected channel, range and probe
   ratio. Stop recording, calibration or a Bode sweep first.
3. **F1 Start** starts a session lasting at most **one hour (3600 seconds)**. NET temporarily uses
   one channel, DC coupling, no interleave/range boost, automatic trigger,
   rolling acquisition, 2 s/div and a 65536-sample record. The other channel is
   disabled. Allow approximately 20 seconds to fill the first analysis window.
4. **F2 Metric** cycles AM, FM and residual voltage. **F3 View** cycles spectrum,
   one-hour trend and history. Arrow keys move the spectrum or history cursor.
5. **F1 Stop** saves the log and restores the original acquisition settings.
   The result remains available for inspection. **F4 Exit** closes the panel;
   MODE also exits. A long HOLD/SAVE press captures a screenshot.

The normal FFT/decoder is suspended while NET owns its capture and FFT workspace.
Host acquisition/configuration requests are refused during the session. Source
or scale changes stop the session instead of silently mixing unlike readings.
Original scope settings and the previous hold/run state are restored on Stop or Exit.

NET prevents idle power-off while active; low-battery shutdown still applies.
Battery runtime is not guaranteed. Use an appropriate power arrangement
with an isolated measurement input. The USB-ground warning in the manufacturer
manual continues to apply.

## What the three spectra mean

| Metric | Quantity | Spectrum unit | Example |
|---|---|---|---|
| AM | Relative variation in the amplitude of the approximately 50 Hz component | % peak | A 2% modulation at 3.5 Hz gives a peak near 3.5 Hz of about 2% |
| FM | Variation in the instantaneous frequency of that component | mHz peak | 30 mHz means ±0.030 Hz for a sinusoidal modulation |
| Residual | Low-frequency voltage after fitting/subtracting the carrier and DC | V peak, referred through the configured probe ratio | A separate 2 V peak, 3.5 Hz voltage gives about 2 V |

The plot spans **0–10 Hz**, highlighting **3–4 Hz**. The band's RMS and the
largest spectral peak are different quantities: a single sinusoid's band RMS
is its peak amplitude divided by sqrt(2), when the whole tone lies in the band.
The largest peak may lie outside 3–4 Hz. The noise value is a median spectral-bin
amplitude estimate, not an instrument accuracy or an alarm threshold.

A 3.5 Hz amplitude modulation of a 50 Hz sine produces sidebands at 46.5 and
53.5 Hz. Simply notching 50 Hz and showing a 0–10 Hz raw-voltage FFT would miss
that modulation. NET therefore demodulates the amplitude and phase as well as
analysing residual voltage. The displayed RMS voltage is **AC RMS** of the whole
sampled waveform: DC is removed, harmonics are included. With an AC-AC adapter,
it describes the secondary voltage unless a valid conversion ratio is applied.

## Analysis and limitations

- Analysis uses about 20 seconds of continuous rolling samples and updates
  approximately every 2 seconds. Overlapping updates are not independent samples.
- Hysteretic crossings and regression estimate the carrier; a least-squares
  sine/cosine/DC fit checks coherent carrier energy. The accepted carrier is
  approximately 45–55 Hz. This version is intended for 50 Hz networks.
- Complex demodulation with a four-boxcar FIR extracts AM and FM. The residual
  follows a separate subtraction/filter path. The filter response is compensated
  over the displayed band. A Hann window feeds a 2048-point real FFT.
- The 20-second observation gives roughly 0.05 Hz bin spacing and approximately
  0.076 Hz Hann equivalent noise bandwidth. Zero-padding and the 256 display
  points do not improve physical resolution. CSV `resolution_hz` reports the
  actual Hann equivalent noise bandwidth for each observation.
- DC coupling is required for credible additive low-frequency voltage. Invalid
  calibration or AC coupling suppresses residual-voltage results. AM and FM can
  still be available with explicit quality flags.
- Clipping, low signal, missing carrier, missing calibration, unverified timing,
  short windows and acquisition gaps are flagged. A clipping flag does not make
  the plotted amplitude quantitatively trustworthy; correct the range first.
- The ADC is 8-bit. Quantisation, noise, analogue bandwidth/response, sample-clock
  accuracy and the sensor transfer function limit useful sensitivity. Passing
  synthetic tests is not a hardware noise-floor or accuracy specification.
- At approximately 3.28 kS/s, analogue components above approximately 1.64 kHz
  can alias into the sampled signal. The software FIR cannot undo aliasing that
  has already happened at acquisition. A suitable sensor/analogue filter and
  hardware validation are needed where high-frequency disturbances are present.
- This is a local voltage diagnostic, not a PMU, a certified power-quality meter,
  an IEC 61000-4-15 flickermeter, a Pst/Plt measurement or blackout prediction.
  It does not measure active/reactive power or identify an oscillation's source.

## One-hour history and storage

There is no RTC. Times are **elapsed session time**, not wall-clock/UTC. CSV
also records the acquisition window's device-uptime timestamps. Note the real
start time separately if correlating with other equipment.

- Internal flash: `/openosc/LOGS/NETnnnnn.CSV`, unique filenames.
- Every 20 seconds: one row with validity, flags, sample interval, sequence,
  rate, duration, spectral resolution, coverage, gap count, AC RMS, carrier
  frequency, volts/code, clipping and all three spectral metrics.
- Trend and History share the same **180 individual 20-second rows**, covering
  the complete one-hour session. There are no six-minute summary buckets.
  Each row retains all three band values, peak frequencies, voltage, carrier
  frequency and quality. Invalid observations remain visible as gaps.
- All 20-second rows remain in the file. The session stops automatically at
  3600 seconds; stopping earlier also writes its partial final interval.
  Full spectra and raw waveforms are not stored every two seconds.
- The history uses 7928 bytes. The session allocation is capped at 14000 bytes
  and DSP reuses the normal FFT workspace, leaving room in the shared UI heap.
- Stop retains the current in-memory plot/history. Exit frees it. This version
  does not reopen old CSV logs on the scope; saved files can be reviewed on a PC.
- A 256 KiB file budget plus the file writer's free-space margin is required
  before starting. This is a conservative preflight check, not a disk
  reservation. Writes check remaining space and stop on failure.
- The active file is `.TMP`, synchronized every minute. A normal stop verifies
  the file and renames it to `.CSV`. A partial `.TMP` is retained after an error
  or interrupted shutdown. Sudden power loss can lose recent unsynchronized
  data; FAT storage is not a transactional journal or a zero-loss guarantee.
- Repeated/stale frames do not count as new data. Coverage is the union of
  observed acquisition intervals, not overlap multiplied by the number of FFTs.
  Missing observations are written as invalid rows with empty numeric metrics,
  rather than invented zero measurements.

Stop and allow saving to finish before entering Recovery to copy files. Keep
the original CSV/TMP for analysis; do not overwrite it with an editor's export.
The schema's `fm_*_mhz` spelling means **millihertz**, matching the `mHz` header
comment and display, not megahertz.

## A day in the Windows app

The requested split is **one hour on the scope, one day live in Windows**.
The PC session receives raw waveforms through USB and analyses/logs them on the
computer. Stop the standalone NET session before starting the PC acquisition;
the two sessions do not share ownership of the scope capture.

Native CSV times are elapsed time and device uptime. PC logs add the computer's
UTC timestamps, so the computer clock must be correct when comparing other
records. A PC timestamp is not a GPS-synchronised PMU measurement. See the
Windows app's instructions for its controls, storage and day-long workflow.

## Research context

The Dutch 3.5 Hz observations involve voltage/frequency oscillations and ongoing
research into their sources; the evidence is not a universal proof that every
local 3.5 Hz peak is caused by solar inverters. The CIGRE presentation discusses
phasor-domain behaviour and observations at different voltage levels.
[Tim Slangen / Stedin presentation](https://www.cigre.nl/wp-content/uploads/2026/02/Tim-Slangen.pdf).

The Iberian incident involved different observed modes, including approximately
0.63 Hz and 0.2 Hz, and a multi-factor sequence. It should not be equated with the
Dutch 3.5 Hz observation. The final report uses PMU frequency and voltage analysis.
[ENTSO-E report portal](https://www.entsoe.eu/publications/blackout/28-april-2025-iberian-blackout/).
The portable DSP tests include 60-second synthetic records for those slower
modes; the standalone UI currently uses a fixed approximately 20-second window.

## Development checks

Native DSP tests: `python -m platformio test -e native -f test_grid`.
Tracking/history tests: `python -m platformio test -e native -f test_grid_tracking`.
Device build: `python -m platformio run -e firmware`.
Native UI screenshots: `python scripts/test_ui_screens.py --screenshots`.

The nine tracking/history tests include a complete simulated hour with 180 CSV
rows, overlapping-window coverage, clock/sequence wrap, stale samples, gaps,
input-scale changes, retained row details and bounded CSV/history storage.

The portable FFT fallback is exercised on the host. ARM builds use the existing
CMSIS 2048-point RFFT. Hardware throughput, on-device heap use, a real one-hour
scope run and a day-long PC endurance run remain separate checks; see the
packaged validation record for what was actually performed.
