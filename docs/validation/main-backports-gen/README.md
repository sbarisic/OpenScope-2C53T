# Dual 10× GEN loopback on the 2C53T

27–28 December 2026 · `main-backports` at `91bf936` plus local validation fixes · one 224 KiB unit

**Result.** Live timing recovered on both channels. The final build also preserved the captured scale in STOP and exported the X-Y trace. Keep automatic 250 MS/s disabled. The two ADC lanes did not meet the timing budget. Panel pacing fell back to the timer during these checks.

Both passive probes stayed at 10× with both tips on the built-in generator and both clips on GEN ground. No other inputs were attached. USB supplied power and carried diagnostics. Unless stated otherwise the signal was 3.3 Vpp nominal, 50% duty, zero configured offset, both inputs DC coupled and range index 3. Checks were short, each under a minute. The shared clock, source, probes and front ends limit what this test can establish. Use an independent source to determine absolute accuracy.

## What changed on hardware

| Test | Before | After |
|---|---|---|
| 1 kHz sine, RUN | [Timing stayed blank](sine.png) even though levels updated. STOP allowed the timing task to finish. | [Live frequency and duty on both channels](lastlive.png). The timing worker now shares the display priority below input and acquisition. Scratch contention retries separately from invalid records. |
| STOP, then change both axes | Frame 9120 kept the same data but inherited the new timebase and CH1 range. | Frame 1934 kept the same bytes, original range and timebase on both channels. The host received the mismatch flag and zero rate until the controls matched again. |
| 1 kHz sine, X-Y | [USB omitted the plot](view4.png) because raw LCD writes bypassed the screenshot buffer. | [Positive diagonal](lastxy.png) after routing rows through the normal blitter. X-Y skips the seam and discards a snapshot if all four attempts overlap a commit. |
| Paired CH1 acquisition | The Python stream parser discarded the generator lease acknowledgement. | Both start and stop replies were recognized and the tool collected both edge polarities. |

To reproduce the STOP check, set both channels to range 3, timebase 13 (125 kS/s) and select CH1 with vertical adjustment active. Stop, read both channels together, press RIGHT and UP, read again, then LEFT and DOWN and read again. The controls moved to 14 and range 4. The captured header remained 13 and 3. The returned rate went from 125,000 to 0 and back to 125,000. The first and last replies matched exactly. RUN produced a fresh generation.

## Frequency and amplitude

[44 capture summaries](loopback.csv) include the range sweep, coupling changes, trigger choices and pulse checks. These are spot readings of the live estimator, not averages of the exported frames. An empty frequency cell means it was not sampled. A dash means no estimate. The two channels use the same frame ID for each pair.

| Nominal | Sine CH1 (Hz) | Sine CH2 (Hz) | Square CH1 (Hz) | Square CH2 (Hz) |
|---:|---:|---:|---:|---:|
| 1 Hz | — | — | — | — |
| 10 Hz | 9.9981 | 10.0011 | 9.9996 | 9.9995 |
| 100 Hz | 100.0211 | 100.0199 | 99.9914 | 99.9877 |
| 1 kHz | 999.8524 | 999.8402 | 1000.0238 | 1000.1548 |
| 10 kHz | 10000.0469 | 9999.6582 | 9999.5264 | 9999.7695 |
| 25 kHz | 24999.6914 | 24996.1953 | 25001.4785 | 25001.2656 |

- The largest difference from nominal in the 10 Hz–25 kHz table was 0.0211%. At 1 Hz we waited for a settled trace. A 1,024-sample record at 500 S/s covers only about two cycles, below the four-bin requirement. Both traces appeared, with the readout withheld.
- At a 1 kHz setting, triangle, sawtooth, half-wave and pulse read about 1 kHz. Full-wave read about 2 kHz. Noise gave no stable frequency. At 10% and 90% pulse duty, the display showed 10.4% on both channels, then 89.6% and 90.4%. At 50% the signal decreased on both inputs as GEN stepped to 1.0 and 0.2 Vpp. The latter spanned only a few ADC codes at this range.
- The 1 kHz square reached the upper rail (227) on ranges 0–2. Range 3 gave a clear signal without clipping. On range 9 the entire record spanned only four counts. Ignore voltage estimates on clipped or poorly resolved records.
- With a 1 kHz sine the mean fell from roughly 144 to 103 counts on each channel when switched to AC, then returned on DC. The sequence was AC/DC, AC/AC, DC/AC, DC/DC. The [DC Levels view](dc.png) showed averages of 1.73 and 1.75 V.
- For each distinct USB frame we omitted byte zero, then took the 99th minus 1st percentile of the remaining 1,023 counts. CSV spans are the median of those differences times the BNC volts per division times 10 divided by 32. They differ from the LCD peak-to-peak estimator. Correlation uses demeaned channel pairs. Lag is the median integer lag at maximum cross-correlation. On the final 1 kHz sine the correlation was 0.99938 and median lag zero samples. This cannot resolve sub-sample skew.

## Trigger, views and probe compensation

- Tested rising and falling slopes on each channel, four paired frames per combination. Both channels crossed in the selected direction near sample 512. The [trigger readout](trig0.png) used volts. Normal and Auto advanced. Single held generation 29508, and OK rearmed it for generation 29510.
- [FFT](view1.png) and Split placed the peak at 1.0 kHz. [Waterfall](view3.png) filled from the top. Time, FFT, Split, Waterfall and X-Y all advanced the capture counter. [Peak](peak.png) withheld timing while [Average](average.png) and Normal returned frequencies. The USB time-order flag only describes record rotation. It does not identify peak pairs.
- [Probe check](comp.png) used a 1 kHz square at 250 kS/s. Replaying ten distinct paired records through the firmware's `probe_measure` on the host gave mean edge errors of −0.192% on CH1 and −0.291% on CH2. All 20 fits were within ±4%. The operator independently saw **Flat within 4%** on both channels in Settings → Probe Compensation. After MENU, USB confirmed GEN off, 125 kS/s, both channels on range 3, DC, 10×. No trimmer adjustments or calibration writes.

## Acquisition and switching

- In a 4.250 s dual sine interval on build B, generation advanced by 284 (142 captures, 33.4/s), 85 fresh frames were presented (20.0/s), and the timing counters increased by 21 and 22. No additional timing drops, DMA faults or lost keys in that interval. Late and skipped frames occurred. The short-poll scan calibration could estimate roughly 4.08 million CPU cycles per sweep, but phase checks still rejected subsequent observations. Build C reported 10 lock losses in the first 39 seconds. Use `usbstat` for lock losses, probe failures, ignored reads and readout counters. Do not claim sustained scan synchronization or tear-free output.
- Build C rejected streaming entry with GEN active (`NOT_READY`). After switching it off, USB entered the streaming FPGA and returned to the instrument. Two three-second divisor-25 captures at 500 kS/s returned 1,514,496 ramp samples and 1,524,736 CH1 samples with the probes connected to inactive GEN. Both reported zero gaps, bad frames, wrong sessions, rejects and RX errors, known tails and confirmed stops. Both channels advanced from generation 458 to 478 after return. This tests switching and transport with idle wiring. It does not measure continuous throughput on an active input.
- CH1-only routing with the CH2 probe still physically attached to GEN gave 42 rising and 42 falling pairs at 25 kHz square, range 3, timebase 4, 125 MS/s per lane. The edge check accepted 35 rising and 27 falling pairs. The rest were ambiguous. Even using just the accepted pairs, held-out p95 scatter was 19.35 ns against a 0.201 ns budget, with direction or threshold bias, poor phase coverage and incorrect lane spacing. The fitted 8-count bias and 0.5 ns delay are diagnostic only. No correction was applied. A built-in GEN edge cannot qualify analog response at 50 MHz.

## Build and storage checks

| CSV build | Scope | Bytes | Firmware SHA-256 |
|---|---|---:|---|
| A | Initial reproduction | 469172 | `472b814497180e226135c585848029e08e0a6ac1f2930176321fabd534cb9036` |
| B | Live timing and scan calibration, main sweep | 469464 | `fbc0a8c4b9e5e93382a61ce63893b98236c755f0cfd0dbbc3fd6fe685742e962` |
| C | STOP metadata, X-Y and scan counters, targeted retests | 469544 | `169fe35267da51f91eb672828a00770ce32b4bf63d8bac246c1545a12233e0e2` |

C was built with GCC 13.2.1, `SOURCE_DATE_EPOCH=1798416060` and `make -C firmware guest-backports`. Image and RAM installer checks passed. Both FPGA payloads reproduced their wire images. Linker margins were 30,404 bytes of fast flash and 7,944 bytes of RAM after reservations. These are separate from live heap and task watermarks. All 62 firmware test targets, 25 CDC installer checks and 389 tests in 26 strict suites passed without skips in the final run. The first strict rerun exposed a 50 ms wall-clock dependency in the simulated serial drain test. The success case now uses a controlled clock and checks all four polls. The timeout case still runs.

The factory updater loaded the guest. The resident caches are a different format, so guest CDC installation was not exercised. Build C was left running with GEN off. Readback matched both 1 MiB resident cache backups, the internal calibration, flags and settings pages, the 64 KiB external calibration region and 8 KiB at `0xFFD000`. The external settings log appended 47 records of 64 bytes at `0xF10140–0xF10CFF` in previously erased space. All 47 payload CRCs matched. Keep the matching recovery set until the resident firmware is restored. See the [layout and recovery warning](../../design/main-backports.md).

## Hardware work before promotion

1. **Independent references.** Short each channel separately, apply known low DC and an independently timed sine, swap probes and repeat at 1× and 10×. Check offsets, AC response, threshold voltage, gain matching and crosstalk with only one input driven. Include single-channel CH2.
2. **Bandwidth and timing.** Use a fast, independent, phase-diverse source on CH1 alone to check lane spacing and held-out error across frequency. Keep 250 MS/s experimental until that passes. Compare high-frequency gain and trigger stability with a reference instrument.
3. **Display.** Log failed scanline observations under load and compare the panel against an external timing reference. Use high-speed video to check tearing across Time, X-Y, FFT and Waterfall. USB screenshots cannot validate physical scanout.
4. **Streaming.** Use an external source for tones, bursts and noisy inputs at each target divisor. Verify gap counters, final indices, record integrity, reconnect and a longer manual soak.
5. **Controls and recovery.** Check cold boots, saved settings, physical chords and repeats, sound and continuity priority, probe removal, timeout and tool restoration. Exercise tagged guest CDC update and recovery on a dedicated compatible layout.
6. **Power and meter.** Compare battery readings against an independent reference under each load. The backport briefly showed 64% after reset and later 9–10% on USB. This is not a measured discharge. Verify meter HOLD, Relative, graph and statistics with known inputs separately.
