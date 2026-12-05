# NET scanner input research — ZT703S

Research date: 2026-12-05. This documents the evidence available for using the
existing multimeter input instead of an external mains voltage sensor. It does
not establish the circuitry or safety of every hardware revision.

## Findings

The open application receives processed multimeter readings, not an ADC sample
stream. `src/measurement/dmm/uart_dma.cpp` configures UART5 on PB12/PB13 at 9600
baud. `packet.hpp` and `decoder.cpp` parse 18-byte packets containing display
segments, units, range and status. The known commands select functions/ranges and
emulate keys; no documented raw-sample or fast-conversion command was found.
The manufacturer specifies approximately three multimeter readings per second.
This is insufficient for unambiguous live measurement of a 3–4 Hz modulation;
its theoretical Nyquist limit is only 1.5 Hz, before accounting for integration
and filtering. Re-reading a completed result faster does not create samples.

This does **not** prove the DMM's internal converter runs at 3 samples/s. Its
internal conversion clock, integration filter and possible undocumented modes
remain unknown. Increasing the STM32 UART baud rate alone cannot change them.
At 9600 baud, an 18-byte 8N1 packet takes 18.75 ms; the serial bandwidth by itself
is not evidence that the measurement engine can produce faster results.

`src/acquisition/frontend.cpp` can power the DMM while the oscilloscope operates
(`MeterPower`, bit 13). Its known analogue controls select scope channel ranges,
coupling and CH1 interleave. The interleave selector sends CH1 to the two scope
ADCs; it is not a DMM-to-scope selector. No supported route from the protected
DMM divider to a scope ADC was found. Concurrent operation and a shared digital
controller do not imply a shared analogue signal path.

A repair-board post titled ZT703S V4.14 initially appeared to identify
**DM1109EN**, with a T24C02A EEPROM. However, its comments challenge the model:
the photo/dump are identified as ZT702S and the uploader acknowledges a possible
title mistake. It is therefore **not evidence of the ZT703S DMM chip**.
No authoritative chip data sheet establishing a fast/raw mode for this ZT703S
was located. The EEPROM dump is not evidence that its DMM firmware is open or
replaceable. A board schematic or traced, unpowered board and an authoritative
chip interface description would be needed to establish an internal route.
No unknown commands, calibration writes or hardware modifications were tried.

## DMM isolation investigation

An original ZT703S teardown dated 2024-01-07 identifies a **122U31 digital
isolator**. The 2Pai manufacturer data sheet for the pi120U/pi121U/pi122U family
describes pi122U31 as two opposed-direction channels at 150 kbps, using capacitive
isolation. This is consistent with the DMM UART TX/RX link. Consequently, UART5
in the software is **not proof of a direct galvanic connection** to the DMM.
It also means a mains-side DMM analogue node could not simply be wired to the
scope ADC while preserving that isolation.

The chip identification is a useful original-observation lead. The exact
UART traces, isolated power supply/return, DMM COM reference and board-level
working-voltage/impulse rating have not been established. A component's isolation
rating does not rate the complete instrument. No primary source confirming a
direct DMM-COM/BNC common connection was found either. A photo shows the layout
but is insufficient for proving every copper layer and power path.

The manual explicitly establishes shared CH1/CH2 ground and warns about USB.
It does not provide an inter-input isolation specification sufficient here to
approve simultaneous primary-mains DMM and transformer-secondary scope use.
A second meter can check resistance on the disconnected, unpowered instrument:
a low resistance would demonstrate a direct connection; an open reading alone
would not certify safe mains isolation. No such hardware measurement was made.

## Existing-hardware alternatives

| Route | What it could show | Limitation |
|---|---|---|
| DMM logging | Slow RMS/frequency trends | Cannot resolve 3–4 Hz reliably with the known output |
| DMM and scope simultaneously | Two independent readings | Does not connect their analogue paths |
| Existing isolated AC-AC transformer adapter | A low-voltage copy of the 50 Hz waveform, with amplitude/frequency changes | Requires a genuine isolated AC output, transfer/calibration checks; not a faithful direct 3 Hz voltage sensor |
| DC phone charger output | Charger output behaviour | Regulation and filtering obscure or generate fluctuations; unsuitable as a grid-voltage measurement |
| Optical lamp flicker or inductive pickup | An experimental indication | Lamp driver/load/pickup behaviour confounds amplitude; not calibrated grid voltage |

A sound, enclosed, mains-isolated AC-AC transformer adapter is a practical
option if one is already available. OpenEnergyMonitor uses this method for
voltage waveform measurements. The scope connects only to its low-voltage
secondary. An adapter labelled 9 V AC may deliver 10–12 V RMS unloaded; its actual
output must be checked before choosing the scope range. No mains-side work is
needed. A DC output, an autotransformer or an unverified electronic transformer
is not an equivalent substitute.

For 3.5 Hz amplitude modulation, relevant voltage components are near 46.5 and
53.5 Hz around the 50 Hz carrier. An ordinary mains transformer may preserve
these sufficiently for exploratory AM/FM analysis, but that transfer function
has not been validated here. Its ratio, loading, harmonics and temperature can
affect the measurement. Do not interpret secondary volts as primary mains volts
without an established ratio; relative AM and frequency can still be useful.

## Cross-checking the DMM and scope

A stable isolated low-voltage adapter output can be measured by both inputs
and their AC RMS readings compared over a stable interval. For example,
9.82 V on the DMM and 10.00 V on the scope implies a relative correction
9.82/10.00 = 0.982 for that channel, range and configuration. Three DMM
readings per second suffice for this static comparison. This transfers the
DMM's uncertainty; it is not an independent traceable calibration.

That secondary comparison does not establish the adapter's primary-to-secondary
ratio. Its 230 V / 9 V nameplate ratio is a nominal loaded rating, not a measured
unloaded transfer factor. A direct reference measurement of the actual primary
RMS voltage permits an end-to-end ratio:

`mains RMS from suitable reference meter / secondary RMS reported by scope`.

For example, 238.4 V / 10.20 V = 23.37255; subsequent 10.00 V scope readings
correspond to approximately 233.73 V primary voltage under the calibrated
conditions. This end-to-end factor already includes the scope's scale error;
do not apply an additional copy of the same gain correction.

Do not simultaneously connect the built-in DMM to mains and the scope to the
secondary: inter-input isolation has not been established here. With this one
instrument, measurements must be separate, with BNC and USB disconnected during
the mains DMM measurement and the mains DMM leads removed before reconnecting
the scope to the secondary. Use suitably rated leads and the proper DMM input.
A separate appropriately rated multimeter permits simultaneous comparison.
Successive measurements require a stable supply and repeated comparisons to
estimate drift uncertainty. Keep the same scope range, probe, adapter and load.

A single amplitude correction cannot calibrate frequency-dependent distortion,
phase response or the modulation transfer function. Constant gain largely
cancels in relative AM. The DMM frequency display is not assumed to be a better
timebase reference than the scope. Existing firmware gain calibration uses a
DC reference; an automated AC RMS comparison and a separate persisted adapter
profile are **not implemented in NET1**. If added, they should preserve factory
calibration and reject unstable, clipped, held or mismatched-range observations.

## BNC limits and isolation

The manufacturer manual specifies **less than 150 V in 1×** and **less than
300 V in 10×**, expressed as DC plus AC peak. The probe section associates these
limits with the physical probe setting. Selecting 10× in software only changes
the displayed scale. A direct BNC cable does not attenuate the voltage.
230 V RMS sine-wave mains reaches about 325 V peak, before transients, and
therefore exceeds both these published configurations. Never connect the direct
BNC cable to mains for this project.

The same manual states that the two channel grounds are connected and warns
about high voltage on probe ground while USB is connected. These limits are
not a CAT-rating or isolation claim. The DMM input rating does not apply to BNC.
Firmware cannot improve input insulation, transient withstand or physical
attenuation. Use a suitable isolated measurement interface for real mains tests.

## Sources

- [Manufacturer manual, probe safety p. 9, scope specifications p. 35, grounding p. 2](https://www.bulcomp-eng.com/datasheet/ZOYI%20ZT-703S%20-%20User%20Manual.pdf).
- [Repair-board post with disputed model identification](https://remont-aud.net/dump/prochie/izmeritelnye_pribory_i_programmatory/zoyi_zt_703s_shassi_main_board_v4_14/483-1-0-159649) — see comments; cannot establish the ZT703S chip.
- [Earlier open-zt703 DMM documentation](https://github.com/kmikl/open-zt703/blob/main/Documentation/DMM%20Mode.md) — also describes three readings per second; no raw mode documented there.
- [OpenEnergyMonitor: AC-AC voltage sensing](https://docs.openenergymonitor.org/electricity-monitoring/voltage-sensing/measuring-voltage-with-an-acac-power-adapter.html).
- [OpenEnergyMonitor: differences between AC-AC adapters](https://github.com/openenergymonitor/docs/blob/main/main/electricity-monitoring/voltage-sensing/different-acac-power-adapters.md).
- [Original ZT703S teardown identifying the digital isolator](https://www.mydigit.cn/forum.php?mod=viewthread&tid=430979).
- [2Pai manufacturer data sheet, pi120U/pi121U/pi122U family](https://datasheet.lcsc.com/lcsc/2001110831_2Pai-Semi--120U31_C471588.pdf).
- [SammysHP board comparison, ZT703S photograph linked in the hardware section](https://www.sammyshp.de/betablog/post/225).

No 230 V test, physical board trace, DMM internal sample-rate measurement or
adapter transfer-function measurement was performed for this investigation.
