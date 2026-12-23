# Faster meter and oscilloscope measurements

The streaming guest uses two independent paths. The FPGA supplies the two oscilloscope channels. The isolated meter supplies digit reports over USART2. A new LCD transfer cannot create an input sample.

## Meter

The USART2 ISR timestamps the end of each data frame. The RX task keeps the existing raw diagnostic snapshot and writes the parsed value and tick alongside the eight raw history entries. The display task drains those entries before deciding whether to paint. Repeated numeric reports count once apiece. Redrawing a popup adds no samples. Non-numeric and wrong-function reports do not enter Min, Max or Avg. After a gap the chart starts a fresh segment. History loss and RX queue loss are counted separately.

The filter uses displayed counts. It bypasses smoothing on initial data, scale changes, gaps over one second and steps of at least three to four counts depending on observed noise. Smaller changes use a first-order smoother with a 250 ms time constant, shortened to 40 ms during sustained movement. A 0.72-count hysteresis around the displayed digit suppresses chatter. These are filter settings. Factory calibration is unchanged. The filter can hide small transients. Big, Graph and Stats use the same filtered value. The raw protocol, Limits, Fuse and PC3 continuity detection retain their own paths. The displayed value times out after three seconds of silence, or fifteen for capacitance.

### Why the rate stayed unchanged

* Stock's 300-second DC staircase produced 6.05 reports/s in [the reference measurements](../reference/stock_v120_measurements.md). The [captured function words](../../firmware/src/drivers/fpga_meter_plan.c) select functions. The stock command traces examined here do not establish a command for changing integration time or report rate.
* At 9600 8N1 a 12-byte frame occupies about 12.5 ms. The transport has spare time. [EXP-26](../experiments/2026-09-12-26-the-poll-was-safe-because-nobody-listened.md) found that sending acknowledged selectors repeatedly restarts autoranging. Changing that sequence to increase traffic risks relay wear.
* A temporary diagnostic image compared 250, 125 and 250 ms between the same unacknowledged keepalives in DCV. Short open-input windows gave 5.84, 5.33 and 5.38 reports/s. No extra echoes or queue losses appeared. Doubling TX did not increase the observed frame rate. The final firmware retains 250 ms and omits the experiment command.
* The [SPI experiment](dmm_voltage_waveform.md) and [FPGA implementation](../../fpga/rtl/cap3_top.v) rule out using the first SPI response byte as a direct voltage sample on this image. It is the scope frame counter. The scope ADC inputs are separate from V and COM. No alternate source has qualified. The hybrid peak model is exercised only by host replay. There are no estimated digits or spike markers enabled on hardware.

## Oscilloscope

The display task uses its existing stable two-channel snapshot. Levels and Basic use only the amplitude reduction, including trimmed extrema, rail detection and fractional refinement. DC Levels retains its calibrated calculation. A 60 ms presentation interval limits ordinary voltage work. Rendering may defer it. Timing and Basic share a preemptible, idle-priority worker with a private copy of one 1024-sample channel, alternating channels. Each channel becomes eligible after 180 ms on a new capture. There is only one outstanding job. The worker never owns the LCD.

The worker uses the same full record and spectral estimators as before. Frequency scratch has a nonblocking interlock against concurrent USB measurements. A busy estimator declines that attempt. The last accepted Hz can survive transient refusals for up to two seconds while running. A low sampling rate invalidates dependent fields immediately. Settings changes invalidate outstanding work. STOP allows completion from the frozen record. The existing timer and scan pacing, acquisition protocol, gain and zero calibration remain unchanged.

## Reproducing the checks

Run `make -C firmware test-measure-refresh` for timestamp rollover, amplitude equivalence, meter history, jitter, expiry and provisional peak replay. Run `python3 scripts/compare_measurements.py reference.elf candidate.elf` with matching bin files, Unicorn and arm-none-eabi-nm. The linked ARM checks compare full results, fractional refinement and spectral decisions. The host tests compare the shortened level pass against the full pass.

Use `ui drawstat reset` followed by `ui drawstat measure` over the USB shell. The first line counts per-channel level calculations, timing completions, deferrals and stale jobs. Its two durations are the last per-channel reduction and worker elapsed time in microseconds, including preemption. The second line counts consumed reports, numeric observations, missed ring entries, cumulative RX drops and paints. Latency bins end at 17, 34, 50, 100 and 200 ms, followed by overflow. These timestamps measure completed software draws for the latest sample. They exclude the input-to-conversion delay, physical LCD scanout and reports superseded before a paint. Read the device-wide data and echo counters separately. Worker stack margin is in words.

## Hardware results

Recorded on the 2C53T with the leads and probes removed. The reference guest was CRC32 `99D8618B`. The final CAN-enabled guest, built Dec 23 2026 02:07:17, is 755,464 bytes, CRC32 `18650B43`, SHA-256 `92fb4619dec8c02e920b85ec9a955371d666c2d38f7e4e734707b73682f3bcee`. Slot A was verified after restart. Slot B remained `7F2E693C`. Both 115,638-byte FPGA payloads match the reference. Space remaining in the slot is 2,296 bytes. The map shows 1,640 bytes beyond static reservations. Minimum observed free heap was 7,112 bytes. Sampled display and timing stack margins were 391 and 201 words respectively.

### Basic readout, two channels

All windows below were approximately 2.4 s, AUTO at 1.25 MS/s with scan pacing and Performance selected. Strip cost includes preemption and drawing. The separate timing worker is outside that interval. Rates are approximate because the diagnostic reads bracket slightly different intervals. A completed timing estimate can be a refusal, especially with disconnected inputs.

| View | Reference strip ms | Final strip ms | Voltage passes/s per channel | Timing passes/s per channel | Distinct captures shown/s before → after |
| --- | ---: | ---: | ---: | ---: | ---: |
| Normal | 22.99 | 2.32 | 14.8 | 5.3–5.8 | 42.4 → 41.9 |
| Persistence | — | 2.04 | 12.8 | 4.9 | — → 24.3 |
| FFT | 18.66 | 2.37 | 15.6 | 4.9 | 26.8 → 28.8 |
| Split | 17.05 | 2.26 | 14.8 | 4.9–5.3 | 27.3 → 27.9 |
| Waterfall | 20.36 | 2.34 | 15.2 | 5.4 | 28.5 → 30.5 |

The comparable reference had no Persistence capture. The first Normal acquisition comparison fell from 56.0 to 50.5 commits/s. A 6.53 s follow-up gave 56.0 commits/s, 45.5 distinct shown/s and 97 voltage passes per channel. A repeatable acquisition loss was not established. The faster readout does not imply 60 FPS. Spectrum and persistence still missed frame deadlines. The final session included clock resynchronization and UI transitions. The 20 ms meter result below applies only to the steady layout checks.

With the display stopped, no new captures or strip work were counted after settling. Levels and DC Levels each performed 26 reductions per channel and zero timing jobs in their short windows. Hiding the bar suppressed calculations in Time, Persistence, FFT and Split. Waterfall deliberately uses a fixed bar in `scope_layout_latch`. It continued to update when the Off setting was requested. Concurrent USB frequency and measurement queries returned without a hang. No LCD DMA fault or expired acquisition snapshot was recorded.

### Meter

Each DCV layout window ran for about 4.4 s after selection. Counts below are diagnostic totals since reset. Big can retain a steady digit string while history advances. A newer report can also supersede one before paint.

| Layout | Numeric reports | Timed paints | Up to 17 ms | 18–34 ms | Worst ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Big | 26 | 13 | 10 | 3 | 20 |
| Graph | 27 | 27 | 27 | 0 | 17 |
| Stats | 26 | 24 | 21 | 3 | 20 |

Across those 64 timed paints, none exceeded 20 ms. No history or queue losses were observed. A disconnected-input sweep over AC voltage, DC and AC mA and A, resistance, continuity, diode, capacitance and temperature found about 5.0–6.1 data frames/s in short windows. Open resistance, diode and continuity produced no numeric samples, as expected. Returning to DCV restored live reports, Big layout and Meter startup.

**Limits.** The short disconnected tests do not establish independent conversion rates, response to an applied voltage, AC accuracy, real contact timing, long-term stability or range-specific precision. Known stimuli and a separate timing reference are needed for those checks. Physical CAN handover was not exercised because leaving that view requires a local button. Calibration and gain tables were unchanged. The local raw evidence, builds, reference comparison and test logs are under `../validation/measurement-refresh/`. The `v1` logs describe the temporary cadence build and `v2` the final image. The file `check-hiddenwaterfall.json` records the fixed visible bar.
