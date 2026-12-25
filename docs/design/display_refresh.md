# Display refresh on the 2C53T streaming build

Build with `make guest-stream CAN_LISTEN=1` from firmware after preparing both scope and streaming FPGA images. Add `DISPLAY_PIPELINE=0` for the older display loop. The display work does not change the FPGA design or the factory calibration.

## Controls

* In Settings, choose **Rendering** and press OK. Performance keeps the fastest clock and skips missed deadlines. Quality adds a softer persistence trail and reduces the scheduled rate after repeated overruns. It can drop to half or a third of the frame clock and tries to recover after two seconds with headroom. There is one global choice.
* **Math / Persist → Trace** cycles Normal, Persistence and Envelope for the time view. This selection lasts for the session. Normal uses the newest stable pair. Persistence keeps a fading hit map, with one step per 120 ms and two bits per channel. Envelope plots each column's extremes from intervening records. The modes cannot recover pulses missed by the acquisition hardware.
* Startup retains the four original words in its dedicated internal page. Quality appends a tag and its inverse. Select Performance before rolling back so the older startup writer sees an erased tail. Older firmware can read a valid startup choice but refuses to edit an unfamiliar tail. An interrupted page erase can reset the choices.

## Timing and ownership

The display task uses 4,000,000-cycle deadlines at 240 MHz. It probes MADCTL, COLMOD and GSCAN between frames. The median of eight plausible periods sets the scan clock. It follows scan phase, skips late starts and retries failed probes after three seconds on the timer. The pattern supports testing either column direction. Phase lock alone cannot establish the visible landscape scan direction or guarantee an intact image. Until the physical scan has been mapped, the guard is a frame-start estimate.

A busy redraw can hide the scan counter rollover. During calibration,
short intervals on a single sweep give the line time from accumulated
cycles divided by total lines advanced. After a long redraw, subtract
the signed change in scan position from the elapsed time. The remaining
duration can cover one or two full sweeps. The 318–420 line acceptance
range keeps those cases separate. A read interrupted for more than
250 µs cannot supply a reliable timestamp and is skipped. The timer
keeps pacing frames while waiting for eight consistent measurements.
While locked, the presenter tolerates one isolated bad read. The
`ignored` counter in `ui present` tracks these reads.

In the two-channel time view, a column can have two separate changed
regions. When there are at least 16 unchanged pixels between the regions,
the display driver can skip the gap. Overlapping traces and overlays
still need a combined repaint. A host test checks 100,000 randomized
changes against the old and new trace extents.

In short runs with both inputs open at 125 MS/s (timebase 04), this
reduced LCD writes from 17,498 to 2,449 pixels per frame. The observed
display rate rose from 42.9 to 59.1 frames/s. Capture commits went from
193 to 150/s in those windows. The earlier run changed sync modes and
the later one stayed locked, so these numbers include scheduler effects.
At 1.25 MS/s the display was already near 59 frames/s and writes fell from
10,226 to 2,079 pixels per frame. These results depend on trace spacing
and activity. They do not predict the cost of dense overlapping signals.

DMA2 channel 1 sends eligible RGB565 runs of 56 to 320 contiguous pixels. In mixed mode, vertical columns use a combined CPU and shadow loop. The waterfall streams indexed rows using a prequantized screenshot palette. Two 320-pixel strips cost 1,280 bytes. The next bus operation drains a pending strip with a bounded poll. A failed transfer reissues the entire window on the CPU and latches CPU mode until reboot. Small patches and fills keep the CPU path. The indexed shadow follows completed transfers. The power overlay takes ownership after outstanding work retires.

Acquisition keeps running in its own task. Established AUTO free run at 1.25 MS/s or faster uses a 12 ms minimum wait for ordinary record lengths. The original slow-trigger grace period and explicit wait overrides take precedence. When PC0 stays low across eight unstrobing pairs, the scope task repeats the FPGA's bank-release command. The releases counter records these retries. The screen copies one even generation of both channels and the averaging fractions, retries on a concurrent publication and defers the update on failure. History uses separate producer and consumer banks in the shared pool. The persistence allocation now totals 71,680 bytes, including 2,560 bytes of word-aligned damage flags, released when leaving the time view. Changing view also invalidates the incremental trace cache. FFT reuses a result only for the same record, configuration and pool ownership. Waterfall history stays circular. The settings list uses `present_rows` with a page identity, scroll offset and selection. A future launcher can reuse this invalidation rule and `present_clip`.

### Waterfall acquisition

Select **View → Waterfall**, **Auto** trigger and **Normal** acquisition.
From 500 S/s through 50 kS/s the instrument FPGA sends a continuous
sequence of tagged blocks. Each holds 256 simultaneous samples per
channel. Four consecutive blocks prime the first spectrum. Each later
block replaces the oldest 256 samples in the 1,024-sample window.
At 5 kS/s that is a 204.8 ms window and a 51.2 ms hop. A new FFT
can be computed 19.53 times per second while preserving the original
observation time. USB Streaming remains a separate mode.

Waterfall in Auto ignores trigger polarity. Normal and Single trigger
modes retain their trigger requirements. Faster timebases and averaging
use the ordinary recorder. At high rates the display can analyze a subset
of published windows. Pixels scroll with elapsed time even between FFTs.
The initial interval height accounts for the hop and selected span.
STOP freezes the history. Resuming, changing the range, changing coupling
or changing the timebase starts a fresh window. After a missing bank the
receiver waits for four consecutive banks so the FFT never spans a gap.

Use `ui present` to compare `wf_banks`, `wf_windows`, `wf_lost` (missing
bank tags) and `wf_resets` (read error or stalled producer) against
`fft_n` and `rows`. A row can contain peak values from several FFTs.

#### Bench results on one 2C53T

With CH1 enabled, Auto trigger, normal acquisition, a 2 s span and
6.40 ms/div (5 kS/s), the earlier build analyzed 18 spectra in 5.006 s.
After switching to USB Streaming and back, the new build analyzed all
119 windows in 6.063 s. The display drew 40.2 frames/s and completed
14.0 history rows/s. No missing blocks, resets, unknown intervals or
gaps were counted during this steady run. The theoretical hop rate
is 19.53/s. Short measurements vary by a window at their boundaries.

A separate two-channel check verified the shared samples across 41
successive record transitions. STOP held both waveform IDs and sample
contents stable. RUN collected four blocks before publishing again.
A short sweep across the seven rates found no missing blocks. At
50 kS/s the FPGA supplied about 195 windows/s and the MCU analyzed
about 29/s. Some intervals at higher rates contained no analyzed
spectrum. These tests used disconnected inputs and measure timing
and continuity only. They do not establish analog frequency accuracy.

## Measurement

Run `python scripts/drawstat_bench.py --scope COM16 --present --seconds 5` with the correct port. This form only observes the selected view. The original form without `--present` drives external equipment and changes modes.

* `ui present` reports the clock, redraw histogram, source and bus counters. `fail` codes 1, 2 and 3 indicate the identity check, implausible line samples and probe timeout. Timer mode has no verified panel rate.
* `ui present timer` and `ui present auto` control probing. `cpu`, `dma` and `mixed` select the transfer preference. Mixed is the default. `reset` clears counters on the next display pass.
* In the scope time view use `ui present pattern` for a moving full-screen test. Use `ui present reverse` or `ui present forward` to change write order. Any key or `ui present stop` exits. Restore forward order, auto probing and mixed transfers after comparisons.
* Slots count scheduler opportunities. Frames count passes with completed pixel writes, including UI changes. Fresh counts hardware handovers, commits count accepted records and shown counts distinct source generations associated with a paint. Forced records can contribute to those totals. Equal traces can skip writes. The histogram reports upper bounds on wall time including preemption. The input timer measures time to a subsequent paint, not optical latency.

Host checks include `make test-presenter test-lcd-shadow` in firmware, `make test` in emulator/web and `python scripts/test_drawstat_bench.py` at the root. The native trace harness separately compiles the new time view with simulated acquisition. Physical scan direction, DAC contention, end-to-end latency and real input rates require hardware measurements.


## Measurements on the 2C53T

The tested image was the Dec 23 2026 00:43:32 guest build with CAN enabled, 744,784 bytes, CRC32 9C14C8D9. Slot B retained the 736,380-byte pre-display build, CRC32 7F2E693C. Both embedded 115,638-byte FPGA payloads matched the older image. The link left 2,304 bytes between the end of reservations and the initial stack pointer. Minimum free RTOS heap observed after the view sweep was 9,952 bytes. The sampled display stack low-water mark was 427 words out of 768.

These are short USB counter windows of 2.1 to 3.4 seconds in Performance, with the leads disconnected. The timebase was 25.6 µs/div at 1.25 MS/s and AUTO requested records on the idle input. All rows except the forced timer pattern used the measured 58.82 Hz scan clock. Counts include auxiliary UI updates. A draw can cross the sample boundary. Meter updates depend on changing readings, and the meter rows omit the unrelated background FPGA counts.

| View | Draws/s | Handovers/s | Distinct shown/s | Draw p99, ms | Skips | MPixels/s |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Forward full-screen pattern | 58.89 | 62.46 | — | ≤16 | 0 | 4.52 |
| Reverse full-screen pattern | 58.41 | 62.83 | — | ≤17 | 0 | 4.49 |
| Forced timer pattern | 60.15 | 62.44 | — | ≤16 | 0 | 4.62 |
| Time | 56.07 | 62.56 | 55.61 | ≤34 | 8 | 0.142 |
| Envelope | 55.56 | 62.50 | 54.63 | ≤34 | 9 | 0.153 |
| Persistence | 14.73 | 62.15 | 13.81 | >50 | 98 | 0.770 |
| FFT | 27.35 | 62.59 | 26.43 | >50 | 68 | 1.45 |
| Split | 25.93 | 62.50 | 25.46 | >50 | 72 | 1.40 |
| Waterfall | 28.72 | 62.53 | 27.79 | >50 | 69 | 1.57 |
| X-Y | 24.11 | 62.12 | 24.11 | >50 | 74 | 1.34 |
| Meter Big | 3.10 | — | — | ≤6 | 0 | 0.010 |
| Meter Graph | 4.05 | — | — | ≤6 | 0 | 0.004 |
| Meter Stats | 4.07 | — | — | ≤8 | 1 | 0.005 |

Both history modes accumulated 135 of 135 records in their respective windows. The pattern hit all 198 scheduled slots in forward order, with one late completion. Time view still lost deadlines. The measurement strip averaged 22.5 ms, longer than the 17 ms panel period. FFT math and column rendering averaged 12.7 and 12.0 ms respectively. Persistence recomposes the whole band. These costs limit sustainable rates.

On the first build, one transition left PC0 low, with continuous polls but no handovers. Releasing FPGA streaming with command 30 00 restored acquisition. After the revised build's CAN Monitor exit, acquisition resumed at 62.42 records/s with no manual release. The fallback release counter remained zero, so that extra retry path was not exercised. A temporary loss of scan lock recovered on its own. Final diagnostics showed no DMA faults, SPI3 timeouts or expired snapshots.

### Remaining validation

The measurements do not establish optical freedom from tearing, sustained throughput on a dense two-channel signal, or a button-to-visible latency percentile. The worst input-to-next-paint interval observed across transitions was 123 ms. Quality adaptation and interrupted settings writes have host coverage. A physical Quality save and rollback, concurrent DAC and bus traffic, and a mapped scan position for each strip still need verification. The timer, hardware lock, and two write directions are available for comparison. No panel refresh registers were retuned.

## Incremental Persistence, FFT, Split and Waterfall

The display task consumes view, window, span, zoom, reference and AUTO requests between draws. It owns live FFT computation. The acquisition task publishes the record generation, rate code, recent handover ticks and sample data together. Those times describe availability, with millisecond resolution. They are unsuitable for measuring trigger delay.

* Persistence still records both channels in separate bit planes and ages in 120 ms steps. Every change to a four-row group, including the final fade to black, marks it dirty. A column covers its old and new trace, trail damage and the extra Quality edge. Dense damage can still require the whole column. The producer never waits for the LCD.
* FFT and Split retain 1,023 usable samples, the fractional corrections, the chosen window, a zero-padded 4,096-point transform and all 2,048 output bins. A secondary orange trace shows recent per-column maxima in ten 100 ms buckets. The color fades with age. Readings follow the live spectrum. Split uses the same generation for both halves. A zoom change rebuilds the history from the available spectrum.
* An optional extra transform can run once per available presentation slot. It requires a new complete record, an idle input queue and enough time for a snapshot, the largest recent analysis cost, 12.5% headroom and 1 ms more. Late work causes a backoff. Average and hold disable speculative work. Missed records remain possible.
* In Waterfall use **MOVE / Span** to cycle 1, 2, 5 and 10 seconds. The session starts at 2 seconds. A span or frequency-axis change starts fresh history. The 56 base intervals use integer time with remainder carry. With sustained low analysis rates, groups of 2, 4, 8, 16 or 32 intervals collect peaks into taller rows. The active row grows in pixel steps with elapsed running time. Each column holds its strongest observed level before palette conversion. Bright points in the same row can come from different captures. Dark red marks missing handovers and gray marks unanalysed or uncertain intervals. Quiet spectral bins use the normal palette. STOP freezes history.

### Memory and diagnostics

The live build limits the input scratch to 1,024 signed samples. The other 6,144 bytes hold display state, cached strip cells, palette, time metadata and interval maxima. The transform uses its original full-length float buffers. The FFT pool tail alternates between 56 × 320 indexed pixels and the peak buckets plus bar, label and Split caches. Compile-time checks enforce both layouts. The live renderer allocates no new framebuffer or heap storage.

`ui present half` requests one opportunity per two scans. `ui present full` restores normal pacing. Quality can adapt further. `ui present detail` enables per-stage maxima for windowing, transform, magnitude, logarithms and peak processing. Use `ui present brief` to disable these. Reset before a single-view sample and allow the change to settle. The common snapshot reports cumulative counts including completed on-time paints, idle slots, FFT runs, extra analyses, skipped records, interval closures and gaps. Time maxima are inclusive and can overlap. Use `ui drawstat` for preemption and strip cost. Compare frame rate, distinct sources, deadline misses and completed rows independently.

### Offline validation

The native renderer test compares each changed frame with a forced full redraw of the same capture. It exercises time rollover, held data, transient inputs, changes of mapping, a CAN pool takeover and a delayed capture. These write counts are simulated and exclude the rest of the UI.

| Workload | Frames | Incremental pixel writes | Full pixel writes |
| --- | ---: | ---: | ---: |
| Sparse Persistence | 80 | 192,789 | 4,300,800 |
| FFT | 180 | 1,740,491 | 9,676,800 |
| Split | 180 | 1,126,532 | 9,676,800 |
| Waterfall | 180 | 2,416,808 | 9,922,560 |

Use `make test-spectrum-history test-fft test-fft-live test-presenter test-lcd-shadow` in firmware and `make test` in emulator/web. Run `python scripts/compare_display_fft.py reference.elf candidate.elf` with matching binary files, Unicorn and arm-none-eabi-nm. The two linked ARM images produced identical live, averaged and held bins and peak metadata for all 25 cases across five windows.

### Installed build and short device samples

The Dec 23 2026 01:27:14 CAN-enabled guest is 751,456 bytes (CRC32 `99D8618B`, SHA-256 `1860eaaac1ac770d936c8e5cc61f5aa5a73dbb138fb50436e6d18467f829692b`). Slot A was verified before and after the reboot. Slot B remained at `7F2E693C`. Both 115,638-byte FPGA payloads match the reference. The image has 6,304 bytes of slot space left, and the linker leaves 2,416 bytes above the reservations. Minimum observed free heap was 11,104 bytes. The lowest sampled display stack margin was 391 of 768 words. The interrupt stack was not measured at runtime.

Tests used Performance, AUTO, both channels, 1.25 MS/s, probes disconnected and short windows of 2.0–2.2 seconds. The following numbers come from the full-rate request with detailed FFT timings disabled. The previous test used forced AUTO captures and scan lock. These captures triggered without a forced handover. The clock fell back to the timer in three views. These are separate workloads, so the two sets of figures do not isolate the effect of the code change.

| View | Clock | Draws/s | Distinct shown/s | Commits/s | On-time paints | Late | Skipped | Worst draw, ms |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Persistence | Timer | 38.64 | 36.31 | 62.38 | 10 | 73 | 35 | 60.91 |
| FFT | Scan | 28.37 | 27.44 | 61.40 | 0 | 59 | 67 | 51.41 |
| Split | Timer | 33.97 | 33.97 | 62.35 | 0 | 73 | 47 | 48.62 |
| Waterfall, 2 s | Timer | 47.91 | 43.26 | 65.58 | 12 | 90 | 23 | 49.80 |

Worst draw is the maximum since the per-view counter reset, including settling time. On-time paints count scheduled starts that wrote pixels and finished by the next deadline. Draws include auxiliary paints. A scheduled start may have no changed pixels. The two-scan test used detailed timings and yielded 29.34, 23.39, 28.77 and 29.77 distinct sources/s in the same order. None passed the 99% deadline criterion at either setting. Leave normal pacing enabled. For the next pass, focus on measurement scheduling and FFT column composition. The strip took 19.5–24.7 ms per update in the full-rate samples. FFT analysis and columns averaged 10.93 and 13.39 ms, including preemption.

Persistence accumulated 134 of 134 commits at full rate and 132 of 132 at half rate. No DMA faults or expired snapshots were observed. MOVE cycled through all four Waterfall settings. The 10 s span closed 12 intervals in 2.15 s (5.58/s). Two extra analyses fit into that sample with no late extra completions. No spare analyses fit into the full-rate FFT or Split samples. Coverage remains limited by CPU time. The scope was returned to Time, Normal, full-rate automatic sync with the 2 s span and Meter startup retained.

The raw captures, build logs, symbol and stack reports, reference comparison and installer checks are in `validation/display/spectrum/` in the parent workspace. Dense calibrated input, optical tearing, Quality under load and a physical CAN handover on this build remain unverified. A simulated owner change exercised the excluded CAN memory region.
