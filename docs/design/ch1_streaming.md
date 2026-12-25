# Continuous CH1 streaming (experimental)

In the [Windows monitor](../../tools/OpenScope.Streaming/README.md), choose
**Streaming** for analog CH1 and **Diagnostics** for FPGA and MCU patterns
and rate qualification. Use **Oscilloscope** for individual captures or
**Multimeter** for filtered meter logging in the instrument image.
**Recordings** opens a saved stream by its JSONL index or matching U8 file.

Select **Streaming** in the connected sidebar or choose **MENU → USB Streaming**
on the handheld. The app follows handheld changes and reconnects by USB serial.
A connected receiver can start sampling as soon as the streaming image is ready. The
`guest-stream` firmware contains two FPGA configurations. Entering streaming
restarts the MCU and loads the streaming image. **OK** stops it and restarts
into the instrument image with the mode picker open. USB briefly disappears
in each direction. Stop recording in the receiver before a local exit.
A normal power-on still uses your saved startup setting.

Entering Multimeter selects the
requested function on the meter chip, as in `guest-coldtrace-meter`. Allow a
few seconds for the reading to settle. Leaving restores the scope input ranges.
The instrument image uses DAC channel 2 for the signal generator. Use an
external signal source for analog checks in the separate streaming image.

In the scope time view, each vertical division spans 32 ADC counts at the
selected range. With a valid factory table, the center of **each channel's
band** represents estimated 0 V. A DC input moves the trace away from that
line. Split view keeps the same scale and can crop large signals. The normal
scope record still subtracts 28 from the ADC code and clamps at 0, so its
negative headroom is about 100 counts. USB samples retain both raw rails.

Use `fpga scope graticule` to inspect the two active raw zero estimates in
units of 1/256 count. A reported 0 means the reference is unavailable or
overridden. `fpga scope graticule true` uses the factory zero when available,
otherwise the legacy record code 128. `fpga scope graticule centered` centers
the visible signal for voltage differences. `fpga scope graticule auto` fits it
to the screen. Invalid pages retain the old fixed DAC settings and start in
centered mode.

The receiver records unsigned 8-bit CH1 samples before audio processing.
The compatibility rate is 250 kS/s. Manual selection offers rates up to
6.25 MS/s. Rates marked with an asterisk depend on the input compressing
enough for USB. A signal change can exceed the link budget at any time,
even after a clean start. The playback latency target is 100–200 ms.
A boxcar average attenuates some out-of-band signals but does not prevent
all aliases. The 48 kHz resampler cannot undo aliases in the input.

For faster signals select **Oscilloscope** on the device, enable the channel
and use Normal acquisition. Choose **Scope CH1**, **Scope CH2** or **CH1 + CH2** on the PC
before connecting. The timebase, range and trigger stay under device control.
These three sources request individual records at up to 125 MS/s and skip the first
unreliable code. Zoom from 1× (1,023 usable codes) to 32× (32 centered codes).
The paired view displays CH1 above CH2. It issues a single mask-3 request
and requires matching capture IDs, ordered samples, timebase and length.
Each vertical axis is relative to its own record mean. Vpp and estimated frequency
use the whole record, even when zoomed. A blank frequency means the record
did not yield a stable estimate. These records have gaps. Choose **Analog
input** in USB Streaming for continuous recording and audio. For the
fourth scope source, see [interleaved CH1 at 250 MS/s](#fast-ch1-and-the-frequency-counter).

### Continuous spectrum

In USB Streaming, turn on **Live trace** and choose **View → Spectrum**.
The graph uses the latest 8,192 uninterrupted raw samples. It clears
after a gap until it has another complete window. The horizontal axis
runs to half the negotiated sample rate. The same Hann window and level
reference as the snapshot FFT apply. With AM or NFM selected, the dashed
line marks the tuned carrier. The signed offset compares the strongest
visible labeled peak to that setting. It can point to a different signal.

Choose **Full band**, **4× zoom**, **16× zoom** or **64× zoom** beside
the View selector. The zoomed plot follows the AM or NFM carrier and
stops at DC and Nyquist. In Direct mode the left edge stays at DC.
At 6.25 MS/s, 64× zoom shows a 48.83 kHz span. Zoom changes which
bins appear and which peaks can be selected. The FFT uses the same
8,192 samples, so close tones do not become easier to resolve.

Switching views leaves recording and playback running. Spectrum has its
own benchmark workload. A time-domain plot qualification does not qualify
the spectrum display, or vice versa. Select the view before starting a
benchmark. During a live session the monitor keeps the negotiated rate
and updates the qualification warning when you switch.

### Live AM and narrowband FM

Choose **Analog input** in the Windows monitor, enable **Listen**, then
choose **AM** or **NFM** before connecting. Enter the carrier in kHz.
For example, enter `100` for a 100 kHz carrier at 250 kS/s. Start with
low volume. Disconnect to change detector mode. **Direct** remains
the default for microphones and other audio signals. Only the listening
path uses the receiver. The trace, voltage readings and raw recording
still represent the original input.

To retune during playback, type the new kHz value and press **Enter**.
**Esc** restores the active value. In **View → Spectrum**, click a
frequency to tune to the nearest labeled peak within eight pixels.
**Shift + click** bypasses snapping. The dashed marker follows the
accepted carrier. The audio path discards the old I/Q buffer and waits
about 115 ms for new samples. The raw recorder and USB clock keep running.
Tuning stays fixed during benchmarks.

On the bench, three retunes per run (98 → 100 → 102 → 100 kHz) kept the
same audio endpoint and recording open. With the spectrum running, AM at
250 kS/s recorded 1,261,568 samples and NFM at 2.5 MS/s recorded 12,563,456.
Both files passed index and length checks without gaps. Fits to their
raw rising edges gave 100,002 Hz to the nearest hertz on the same ESP32
input. These were five-second runs with the volume at zero.

Allow at least 12 kHz between the carrier and both DC and half the input
sample rate. Auto must work at its 250 kS/s compatibility rate, so use a
manual sample rate for carriers above 113 kHz. Auto qualifications are
separate for Direct, AM and NFM. Input aliases remain possible. This
receiver is for narrow signals with an 8 kHz baseband, including NFM
with a few kHz of deviation. Wideband broadcast FM requires a different
front end and bandwidth.

A continuous phase oscillator and four-stage CIC filter reduce the
input to complex samples at about 96–125 kS/s. The audio resampler
low-passes I and Q and converts them to 48 kS/s. AM follows magnitude.
NFM uses the phase difference between consecutive samples, mutes weak
carriers and holds the last audio value for out-of-band phase jumps.
A sample gap clears the receiver state and refills the playback buffer.

Five short hardware runs with silent Windows audio output, plotting and
raw recording had no lost samples or audio underruns. Two used the 100 kHz
tuning and a 1.042 MS/s stream. The others used 2.083, 2.5 and 4.167 MS/s
with compressible square waves. These checks do not qualify Auto.
Replaying the two modulated captures through the monitor's audio code
recovered all 14 changes in each. See the signal details below.

### Offline IQ and AM/FM preview

The optional [CH1 receiver](../../scripts/ch1_sdr.py) reads an analog
USB Streaming recording. Keep the matching `.u8` and `.jsonl` together.
By default it checks the whole index and refuses missing samples, interrupted files
and synthetic sources. Independent scope snapshots have no continuous
phase reference. The receiver cannot join them into a radio recording.

From the repository root, for a 100 kHz carrier with 5 kHz of baseband
on each side and a sample rate above 210.4 kS/s, run

```sh
python -m pip install numpy scipy
python scripts/ch1_sdr.py capture.u8 100000 --search 200 --cutoff 5000 --iq baseband.npy --mode am --wav preview.wav
```

For a completed recording with indexed gaps, add `--longest` to preview
only the longest uninterrupted section. The checker still verifies the
entire file. It rejects interrupted recordings and queue losses that
exceed the indexed gaps. Runs shorter than 10 ms cannot be tuned.
The JSON result includes the absolute input sample index, raw file byte
offset, number of selected samples and total missing samples. For
example, on a 6.25 MS/s capture with nine gaps, 4,608 samples were
missing. The longest run began at sample 12,544,512 and contained
18,886,144 uninterrupted samples (3.022 s).

```sh
python scripts/check_ch1_recording.py capture.u8
python scripts/ch1_sdr.py capture.u8 10000 --cutoff 4000 --longest --search 100
```

By default the preview covers three seconds. Use `--seconds` for up to
60 seconds and `--mode fm` for narrowband FM. Use a new output name
each time. Search is optional and locks once to the strongest nearby
spectral line. Leave it off for a suppressed carrier or a modulated
signal whose sidebands can exceed its carrier. The mixer preserves
phase across processing blocks. Complex64 IQ is at 48 kS/s in ADC counts.
WAV is DC-filtered, normalized mono at 48 kHz. Normalization can make
the noise of an unmodulated carrier quite loud.

The FPGA averages D successive ADC conversions before transmission.
Keep the signal and sidebands below half the selected sample rate.
The averaging filter alone cannot prevent aliasing. For example, a 1 MHz
input recorded at 1.5625 MS/s showed a line near 562.48 kHz. A 500 kHz
square wave at 2.0833 MS/s produced a line near 500.010 kHz. These
bench checks used an ESP32 on CH1 through a 10× probe. AM and FM
recovery were tested separately with synthetic modulation. In two additional
D=12 recordings the generator alternated duty (50% and 9.96% at 100 kHz)
and frequency (99 and 101 kHz). Both demodulators recovered all 14 steps
in their respective files. With tuning fixed at 100 kHz, the FM plateaus
were about −998 and +1,003 Hz. These are slow control changes over USB.
They do not establish continuous audio-band performance.

### Fast CH1 and the frequency counter

Enable CH1 alone, use Normal acquisition and select timebase code 00–04.
The front end routes CH1 to both ADCs. In the streaming firmware, the
display combines the two 125 MS/s lanes on time-ordered hardware reads.
Each pair spans one 8 ns screen column. The live trace includes the
intermediate conversion within the line segment. Timing uses a centered
1,024-sample window at 250 MS/s for faster signals and retains the longer
125 MS/s window below 32 rising crossings. The six-samples-per-period
criterion gives a nominal 41.67 MHz upper limit for that estimator.
The Basic and Timing frequency cells can still decline a multitone input.

FFT, Split and Waterfall use the 2,046 usable interleaved samples in a
4,096-point transform. A bin is about 61 kHz wide. The original acquisition
buffers and USB snapshots remain at 125 MS/s per lane. A 250 MS/s
snapshot does not imply continuous USB throughput or 125 MHz analog
bandwidth. With CH2 on, ordinary independent sampling resumes. Peak
and average records never use interleaving. The instrument still uses
the original per-channel calibration for voltage readings.

For the same reconstruction on Windows choose **CH1 250 MS/s** as
the source before connecting. Leave only CH1 enabled in Oscilloscope
mode at 256 ns/div (timebase 04) with Normal acquisition. The app waits
for a suitable record. Each snapshot shows 2,046 points over 8.184 µs
or 64 points at 32× zoom. Use **Fold one cycle** for a steady tone.
On the bench the monitor received 1,071 distinct 10 MHz captures during
a 4.5 s session including connection time. The archive had no queue drops
and skipped 151 device commits. On replay the PC correctly identified
all 45 saved 40 MHz captures across ranges 3–5. It declined 17 of 45
at 32 MHz. The FPGA counter is useful when the trace has multiple tones.

The reconstruction retains A and matches the B mean to A on each record.
A nine-tap FIR advances B by 0.045 of a lane interval with gain 1/1.02245.
That fit is from one V1.4 instrument. On a separate set of twenty 40 MHz
records the median 85 MHz image went from −26.4 to −47.9 dBc in a host
replay of the embedded code. Results vary with board and range. See the
[measurement procedure](ch1_response.md) to check another instrument.

For an independent edge count choose **SELECT → Readout → Counter**.
Place the trigger threshold between the two states. **Hz** and **N** show
the rounded frequency and rising edge count for the last 41.94304 ms
gate. **Lvl** is the raw trigger code. **Avg** shows Hz over up to 24
consecutive gates (1.007 s). CH2 retains relative Levels. Dashes mean
no valid gate. Zero edges means no qualifying crossing in that gate.

On a steady tone, consecutive counts normally differ by at most one.
The rolling window restarts if the spread exceeds one count, a gate
is lost or the scope changes the acquisition settings. A small step
can take a second to settle. Use **Hz** to follow immediate changes.
A full window gives about 0.99 Hz per count. Oscillator error and
extra crossings from ringing still affect accuracy.

With an ESP32 square wave on CH1 through a 10× probe, the following
readings were observed after the window filled on one unit.
All values are in Hz. The ESP32 and scope have independent clocks.

| ESP32 setting | Latest gate | Avg |
|---:|---:|---:|
| 50 | 48–72 | 50–51 |
| 100 | 95–119 | 99–100 |
| 1,000 | 978–1,001 | 999–1,000 |
| 10,000 | 9,990–10,014 | 10,000–10,001 |
| 1,000,000 | 999,999–1,000,023 | 1,000,020–1,000,021 |
| 8,000,000 | 8,000,159–8,000,183 | 8,000,161–8,000,162 |

See the [FPGA counter description](../../fpga/README.md#gated-ch1-edge-counter)
for the available timebases and accuracy limits. The shell reports
`fpga counter` independently of the visible preset. Use `fpga counter avg`
for the window size (`gates`), total `edges` and rounded `avg_hz`.
In both replies `gate_ns` refers to one gate. The `ui present`
diagnostics include cumulative paired frames and the most recent timing
and spectrum sample rates and peak estimates since reset.

### Recording independent scope captures

Click **Record captures** while connected to a scope source. Choose a new
`*.scope.jsonl` file. Recording starts with the next distinct capture ID.
The writer keeps both channels of a pair together. It ignores duplicates,
including repeated reads in STOP. Changing zoom or folding leaves the
stored samples unchanged. On disconnect the file closes and the viewer
reconnects. Start a new file manually to resume.

The first line identifies the format and UTC start time. Each subsequent
`capture` row has the device ID, timebase, sample rate in Hz (zero if
unverified), ordering flag and one or two channel objects. The current guest records the timebase and both ranges at capture
commit. Earlier firmware reports them at request time. Resume acquisition
after a setting change before analyzing a new record.
For **CH1 250 MS/s**, `pairedCh1` is true. The two objects contain raw
ADC lanes A and B at 125 MS/s. Use the first object's gain for the
reconstructed CH1 signal. A false or absent flag means the source did
not request verified CH1 lanes. Do not infer the route from the traces.
The sample array in each channel is Base64-encoded unsigned bytes with
the unreliable head already removed. The gain applies to differences
at the BNC. Voltage offset is unknown. To read a pair in Python, use

```python
import base64, json

with open("example.scope.jsonl", encoding="utf-8") as file:
    for line in file:
        row = json.loads(line)
        if row["type"] != "capture":
            continue
        for channel in (row["first"], row["second"]):
            if channel:
                samples = base64.b64decode(channel["samples"], validate=True)
                print(row["id"], channel["channel"], len(samples), min(samples), max(samples))
```

`arrivalUs` uses the PC monotonic clock relative to recording start.
`skippedCommits` counts missing pairs of increments in the MCU generation
counter between distinct acquisitions. `queueDrops` counts complete records
lost to a full disk queue. Both counts are cumulative in a recording.
The final `end` line reports totals and the stop reason. If it is absent,
treat the recording as incomplete. There is acquisition dead time even when
both counters are zero. Never concatenate rows to estimate a frequency.

The CH1 picker shows approximate volts per division at the connector (1×).
Each division spans 32 codes. The [CH1 gain table](../calibration/scope_gain.md)
comes from other units. The two widest scales marked ≈ are provisional.
Multiply by the physical probe factor for voltages at the probe tip.

AC voltage is relative to the most recent 250 ms of uninterrupted samples.
For DC, the monitor uses the factory estimate automatically when the scope
supplies it. For a manual override, apply a known 0 V, wait for the input to
settle and click **Set 0 V**. Reconnecting clears the override and reads the
new session's reference. With older firmware or an invalid page, only Vpp
is reported until you set zero. The dashed line marks the active reference.
Readings cover the visible time window. “At rail” indicates possible clipping.
Test patterns use percentages. Raw files retain the original unsigned bytes.

For repetitive high-frequency signals, use a short time span and enable
**Rising edge**. The monitor aligns a recent upward crossing to the first
quarter of the plot and shows **Locked**. For a weak signal spanning
four to seven ADC counts it first checks for a stable repeating waveform.
The frequency fit can use the newest 32,768 contiguous samples even when
zoomed in. On longer spans it can extend the search to the selected window.
The plot free-runs if there is too little history or a gap across the
candidate window. The trigger only changes the display and its voltage
statistics. The recorder and audio keep their own live positions.

### Inspecting fast periodic signals

In a scope source, **Snapshot view → Fold one cycle** plots all the
measured samples of one record by phase. On a paired capture CH1 sets
the horizontal position for both channels. A rise through the fitted
fundamental's mean is placed one quarter across the display. Each
division spans one tenth of the fitted period. The instrument keeps
its native sampling clock. A sparse set of dots can occur when the two
clocks are closely related. No lines are drawn across missing phases.

Folding needs an ordered record, a verified timebase and at least 16
cycles. The viewer estimates phase drift between the two halves, then
checks tone strength and phase consistency across four quarters. If it
cannot establish a stable reference it shows the full time record with
an explanation below the plot. A stable alias can still pass these checks.
Use the normal time view for transients.

### Snapshot spectrum on Windows

Choose **Snapshot view → Spectrum (FFT)** with any scope source. The
plot spans zero through half the sample rate. The monitor removes the
weighted mean, applies a Hann window and transforms one record at a time.
With both channels selected, CH1 is yellow and CH2 is blue. If the time
order or sample clock is unknown the app shows the full time record.
Recording always keeps the original samples.

The strongest peak is labeled in dBFS, relative to a sine spanning 255
ADC codes peak to peak. For a single channel, up to two other peaks
are shown in dBc relative to the strongest one. Labels omit the ends
of the band and peaks below −48 dBFS or 16 times the mean bin power.
The graph still shows these bins. A peak can be a harmonic or an alias.
Zero padding and interpolation refine the label, but the record duration
still limits how close two distinguishable tones can be. At 250 MS/s
the 2,046 usable samples cover 8.184 µs.

**At rail** follows the [instrument thresholds](../../firmware/src/dsp/adc_rail.h)
of 3 and 227 in stored scope records. On interleaved CH1 the check uses
both original lanes before filtering. The continuous stream uses raw
codes and keeps its 0 and 255 thresholds.

The strongest peak was within 0.025% of the requested frequency across
270 saved interleaved captures from 1 to 40 MHz. All 45 captures at
32 MHz also showed peaks near 16 and 48 MHz. On a live 10 MHz test,
225 displayed records gave peaks from 9.99992 to 10.00071 MHz. These
are comparisons with one ESP32 generator on a 10× probe.

## Factory zero in guest-stream

At boot the MCU reads the signature and position endpoints in place from
`0x08006000`. The [decoder](../../firmware/src/drivers/scope_zero.h) accepts
the V1.2.0 signatures 0x55 and 0xAA and checks all 60 pairs, including the
last CH2 word. The span and midpoint bounds are conservative local checks.
There is no known table checksum. A failure disables both channels' factory
references for this boot. The decoder stops at offset 0x127. It never writes
the page or uses the alternating or gain trims. The meter, trigger threshold
and OpenScope volts per count are unchanged.

Each bank holds ten ranges with CH1 and CH2 halfwords interleaved. The
lower positions start at 0x38 and the upper positions at 0xB0. Following
stock V1.2.0, SPI timebase codes 5 and above select bank 0. For lower
codes, code 4 or dual-channel mode selects bank 1. Faster single-channel
settings select bank 2. Streaming forces code 0x0C and bank 0, then
restores the normal scope configuration. The mapping at fast rates is
inferred from stock and still needs verification on the custom FPGA.

The midpoint of the two settings, rounded down, drives DAC1 for CH1 and
TMR13 for CH2. The stock adjustment loop targets raw codes 28 and 228.
Linear interpolation at the integer midpoint gives a raw zero near 128.
The display applies the existing record offset once, giving a center near
record code 100. This is a prediction from the table. Check a shorted input
to measure the residual error on a particular unit. The host regression
`make -C firmware test-scope-zero` checks synthetic pages, every bank,
both channels and the unchanged grid spacing.

## DC Levels on the scope

In the time view, press **SELECT** (Measure), then **TRIGGER** (Readout)
until **DC Levels** appears. Starting on Basic takes three presses. The
preset resets to Basic on reboot. The scope shows one row per enabled
channel. Use DC coupling and match the probe setting to the physical probe.

| Field | Reading |
| --- | --- |
| Max | Highest signed voltage relative to factory zero |
| Min | Lowest signed voltage relative to factory zero |
| Avg | Mean voltage, useful for the DC output of a supply |
| Vpp | Max minus Min, including noise and spikes |
| RMS | Root mean square including the DC component |

Each row uses the full capture after skipping the known bad first sample.
The measurement uses the recorded fractional counts when averaging is on.
Peak detect skips the first pair and leaves Avg and RMS blank because the
pairs retain only extremes. A mask uses the last three fields of CH2.
Levels still measures deviations from the mean and uses trimmed extremes,
so its Vpp can be smaller. A reading of `.400V` means 400 mV.

`clip` means samples reached a converter rail. Increase volts per division.
`AC` indicates the input lacks DC coupling. `no ref` means the factory zero
or voltage scale is unavailable. The grid zoom and position do not affect
the measurements. Run `make -C firmware test-dc-levels` for the signal,
font width and softkey checks.

## Try the receiver

1. On a device already running the streaming guest, choose MENU → USB Streaming.
   Launch `OpenScope.Monitor.exe` on Windows x64 with .NET 10 Desktop Runtime.
2. Select the matching serial number and port. Use **Scan** after connecting a cable.
   Choose CH1 scale, AC or DC, and **Analog input**. Smaller voltages per
   division give more sensitivity. Start with low playback volume.
3. Select **Auto** or a manual sample rate. Auto starts at 250 kS/s on an
   unqualified setup. **Include disk** tells Auto to allow for recording.
   **Connect** starts monitoring. Choose a time span and adjust **Listen** and
   volume independently. Disconnect before changing physical input settings.
4. **Record raw** creates a new file pair. Stop recording before opening the
   finished files. Closing the app or disconnecting from it ends the session.
   Pressing **OK** locally exits the streaming screen.
5. On cable loss the file is finalized as interrupted. The app retries only the
   same hardware serial, verifies capabilities and reapplies range and coupling.
   If the scope has rebooted, enter the menu again and reconnect. Start a new
   recording manually. Closing the app or pressing OK is a deliberate stop.

**FPGA test** changes every sample and exercises worst-case raw transfer.
**FPGA runs** repeats each code eight times. **FPGA triangle** changes by four
codes per step and reverses direction every 32 samples. Both exercise the
compressor, transport and decoder together. **Packed ramp** uses the
same FPGA samples as **FPGA test** with the MCU lag codec enabled.
Only the plain FPGA test can qualify Auto. The receiver checks the exact
sample sequence for each pattern. **MCU test** skips the FPGA. **MCU +20%** checks transport headroom at 120% of
the requested rate without audio or recording. Only Analog input uses
real CH1 measurements.

## Reproduce the build

Use a Linux checkout with LF line endings for the FPGA and embedded build.
Install the normal [OpenScope dependencies](../building.md#prerequisites) and follow the
[FPGA toolchain instructions](../../fpga/README.md). Run from the repository root.

```sh
bash fpga/setup.sh
bash fpga/build.sh
make -C firmware guest-stream
make -C firmware test-scope-vertical test-stream test-stream-slots test-fw-loader test-remote-proto test-usb-ept-flags
python3 scripts/test_ramfunc_isolated.py --check-bin firmware/build/firmware.bin
python3 -m unittest scripts.test_ownfpga_rates
```

The build produces `firmware/build/firmware.bin` for the **factory IAP guest**
at 0x08007000. Verify the reset vector, app size (maximum 757,760 bytes),
both embedded designs and unit recovery files before a separately authorized update.
Do not install the bootloader, option-byte files or a DFU image. A unit that ran
the stock FPGA design may need a full power cycle including removal of USB
power. Switching images only rewrites volatile FPGA configuration.

**Startup on Boot** saves Scope or Meter in the dedicated 2 KiB internal
flash page at `0x080FF800`. The selection changes only after readback succeeds.
The rendering profile and audio preferences share that page.
The W25Q write policy allows
only slot A (0xD00000–0xDFFFFF) and B (0xE00000–0xEFFFFF). Requests must
fit in one slot. Both slots occupy space inside the stock user volume.
Verify that this space is unallocated on a new unit or after returning to
stock before staging an image. The factory updater still updates its internal
IAP flag. Keep recovery files separate from the source tree.

### Subsequent USB updates

The first cache-enabled build requires factory IAP. After that, disconnect
the monitor to free the COM port, keep the USB cable attached and use
Python with pyserial. Check the RAM installer in the **running** image
before applying an update. Check the new image as well for the next update.

```sh
python scripts/cdc_flash.py firmware/build/firmware.bin --stream-serial SERIAL --slot a
```

Replace SERIAL with the scope's 12-digit USB serial. The tool requires a
unique match. Its 0x34 request with payload `FWC1` leaves the idle streaming
screen via OK. It waits for 0xA3 with the same payload from the normal shell
before staging. Live streams are left alone. Use `--stage-only` to stop after
the upload and device CRC check. Otherwise the scope installs from RAM and
resets automatically. The tool checks the returned serial and build stamp.
Check `fwstat` first and choose the other slot to retain an existing guest
for manual rollback from a working shell. The command above writes A.
An interrupted upload must be restarted from the beginning. Keep power
connected during installation, including the reset and USB re-enumeration.
There is no automatic failover. If the application fails to boot, use MENU
and pinhole reset with USB attached to enter factory IAP.

On Windows with the .NET 10 SDK:

```powershell
Set-Location tools/OpenScope.Streaming
dotnet build -c Release
dotnet test -c Release
dotnet publish Desktop/Desktop.csproj -c Release -r win-x64 --self-contained false
```

For the accelerated 450-million-sample PC test set `$env:CH1_SOAK='1'` before
`dotnet test`. This writes temporary data and checks every byte on readback.
It does not exercise USB, WPF rendering or a sound card.

## Acquisition and timing

* The instrument image includes the full fast capture engine and CAN.
  The streaming image uses its four block RAMs for raw and compressed CH1.
  A configured FPGA interprets SPI3 traffic as user commands. Replaying
  the configuration bytes at runtime left the old image active on the
  test board. The acquisition task instead switches at a transaction
  boundary using a one-shot RAM request across MCU reset. Startup clears
  the request before loading. No firmware slot or FPGA flash is rewritten.
  Scope settings follow the normal boot restore path. Volatile captures
  and unsaved runtime state are lost.
* Boot reads the image signature twice. Diagnostic bytes 18 and 19
  are D2 01 for instrument and D2 3F for streaming. Before acquisition
  starts, the MCU verifies a generated ramp in both halves of the slow
  CH1 RAM or all eight raw streaming banks. It overwrites the instrument
  test pattern with ADC data before handing control to the scope. A failed
  check parks acquisition. Disconnecting USB cannot clear this error.
  OK requests a fresh instrument boot.
* The FPGA runs CH1 on IOR1A, with bit 7 from IOR1B. At 12.5 MS/s it averages
  consecutive groups of D readings, rounding to the nearest integer.
  D ranges from 50 down to 2. The uniform output rate is exactly
  12,500,000 / D S/s relative to the FPGA clock. For example D=25 gives
  500 kS/s. Changing D changes the averaging window and noise bandwidth.
  The averaging divider consumes one quotient bit per oscillator tick
  at D ≥ 5, shifts at D=2 and D=4 and calculates two bits per tick at D=3.
  The input register latches each CH1 byte before addition. The delayed
  sample enable adds one oscillator tick of pipeline latency and keeps
  the first group aligned to START. All intervals in a session are identical.
  The streaming FIFO holds eight banks of 512 codes each.
  Write D to register 0x35 while stopped. Reset defaults to D=50.
* SPI register 0x30 selects normal (0), analog (1) or pattern (3). The
  0x0E diagnostic read at offsets 14–15 returns 53 01 hex. This replaces
  the first of four retired PLL frequency counters. The oscillator window,
  lock flags and trigger diagnostics remain available. On the instrument
  image the [CH1 counter](../../fpga/README.md#gated-ch1-edge-counter)
  now uses the old oscillator count bytes.
  The native build omits the optional ADC pad masks to fit the FPGA.
  Diagnostic bytes 4–7 and 11 return 0x80 placeholders.
* A low PC0 means a complete bank is ready. EXINT0 wakes the reader, which
  also checks the level. SPI opcode 0x31 starts with
  `counter C3 31 D3 tagLo tagHi lenLo lenHi`. With bit 3 of 0x30 set,
  the low ten length bits specify 65–511 encoded bytes or 512 raw bytes.
  Bits 14–15 give the predictor. Bits 10–13 are zero. Otherwise
  ignore the length and read 512 raw bytes. Early chip release preserves the bank.
  Acknowledge only at the last bit. Synchronize ownership toggles in each
  direction. Never write into a bank being read.
* The FPGA advances its 16-bit block tag even on overflow. Extend modulo
  65,536 on the MCU. Reject implausible jumps and stop on a 500 ms source
  timeout, well before a complete tag wrap. Bank time ranges from 2.048 ms down
  to 81.92 µs. The MCU reads the eight prefix bytes, then uses DMA1
  channels 1 and 2 at 60 MHz SPI3 for the body. The task waits for
  completion before publishing the slot. CAN has exclusive ownership
  during its session. The DMA controller mapping is restored on exit.
* The streaming task borrows the 99,840-byte DSP pool for 182 frame slots.
  One stays empty and one is reserved for control. The 180 data slots cover
  369 ms at D=50, 95.85 ms at D=13, 22.12 ms at D=3 and 14.75 ms at D=2. The Windows reader
  adds a separate 256 KiB queue ahead of parsing, audio and recording.
  Keep draining the FPGA if the ring fills
  and count dropped samples. Pump CDC IN in 64-byte chunks from completion
  interrupts, retaining the shared EPT1 fix. Bound a stalled TX queue at
  500 ms and stop if no host heartbeat arrives for three seconds.

## USB wire contract

Use the existing [remote envelope](remote_protocol.md) with DTR asserted.
The outer length is big endian and every multibyte payload field is little
endian. The maximum host request payload remains 256 bytes. All IDs below
are hex. `22/91` stay one-shot waveform capture commands outside streaming.

```text
AA | command:u8 | payload length:u16 BE | payload | XOR(command through payload)

30 CAPS      version:u8 = 1
31 START     session:u32, range:u8, coupling:u8, [source:u8]
32 STOP      session:u32
33 STATUS    session:u32

A0 CAPS      version:u8, mode:u8, format:u8, coupling_mask:u8,
             rate:u32, samples_per_block:u16, range_mask:u16
A1 STATE     version:u8, mode:u8, reason:u8, source:u8,
             session:u32, config:u32, range:u8, coupling:u8, zero_q8:u16,
             next:u64, fpga_lost:u64, mcu_lost:u64, transport_faults:u32
A2 DATA      version:u8, flags:u8, count:u16, session:u32, first:u64,
             sequence:u32, config:u32, samples[count], crc32:u32
82 NAK       error:u8
```

### Native-rate extension (V2)

The table above describes V1. It stays at 250 kS/s. Send CAPS with byte 2
to discover V2. Payload `02 02` requests all 49 divisors (D=50…2).
D=2 requires mask 127 or 255. Payload `02 01` retains D=50…3.
The original `02` probe retains the 57-byte response with D=50…12. A V1 reply or an older device rejecting this probe permits
a V1 session at D=50 only. The receiver checks the negotiated divisor,
session ID, source, coupling, range and codec before it accepts samples.

| Command | V2 payload changes |
| --- | --- |
| A0 | Replace rate with clock Hz. Append codec mask u8, count u8, D values (one byte each), build token u32. |
| 31 | Require source, append D u8 and allowed codec mask u8. |
| A1 | Append clock Hz u32, D u8 and codec mask u8. |
| A2 | Count always 512 decoded samples. Flag 0x08 selects bitmap storage. CRC covers the header and stored bytes. |
| A5 | Compact DATA with a 12-byte header, 512 decoded samples and CRC-32. |
| A6 | Grouped analog DATA. Consecutive 512-sample banks at D=2 or D=5…11. |
| 35 | Request counters with session u32. |
| A4 | Eleven u32 fields in the order below. |

For analog D=2, the monitor first sends CAPS `02 07`. Compared with `02 02`
the reply adds a format mask before the build token. Mask 59 includes
sparse parity planes. On rejection retry `02 06` for mask 27 (packed
moves), then `02 05` for mask 11 (binary, ternary and moving-pair banks).
If that also fails, retry `02 03` for binary (1) or binary and ternary
(3), then `02 02` without grouping.
To enable grouping append the chosen mask (1, 3, 11, 27 or 59) to the
nine-byte V2 START payload with codec mask 255. STATE echoes the chosen
group format mask as byte 50, zero-based.
For D=5…11 the analog monitor probes with `02 04`. The reply follows
the same layout and advertises 4 for groups using the five-tap predictor.
The monitor requests 4 on START, or retries the older `02 01` CAPS on a
negative reply. Sessions without the extra START byte never send A6.
Both A5 and A6 can occur during a grouped session.

The counter snapshot contains session, blocks drained, maximum SPI or
generation cycles, maximum packing cycles, peak queue occupancy, compressed
FPGA blocks, endpoint busy attempts, maximum USB completion gap in cycles,
joined packets, CRC cycles and reference CRC cycles. CPU clock is 240 MHz.
The receiver asks for counters after live STATE responses. The counters
can trail the final STATE. Use the latter for exact sample reconciliation.
V2 may combine the end of one frame and start of another in a USB packet.
Parse the envelope across arbitrary USB read boundaries.

Negotiate mask 1 for raw A2, 3 for raw or bitmap A2, 7 for compact A5
with those formats, 15 for all FPGA predictors, 31 for additional MCU
packing of bitmap data, 63 to also allow prediction on raw data, 127 for
sparse masks or 255 for all of these plus short delta escapes. A5 carries
a u32 session ID and a u64 absolute sample index.
Bits 0–3 are flags, bits 4–6 select the encoding, bit 7 signals a sparse mask except for encoding 15, and bit 8 must be zero. Every block begins on a multiple
of 512. Clear the low nine bits for the index. The CRC covers the header
and stored bytes. Discard frames from other sessions and reject backwards
indices. Sequence and configuration are implicit in the index and session.

The encoder estimates each predictor's cost from the first 128 samples
of the previous bank. It keeps a parallel raw bank and sends that if the
chosen encoding would take 512 bytes or more. Predictions wrap modulo 256.
Each block starts with an absolute literal and resets the slope to zero.

| Predictor | Prediction | Symbol plane | Raw threshold |
| --- | --- | --- | --- |
| 0 | Previous sample | 64 bytes | 448 literals |
| 1 | Previous sample | 128 bytes | 384 literals |
| 2 | Previous sample plus previous step | 128 bytes | 384 literals |
| 3 | Previous sample plus previous step | 64 bytes | 448 literals |

Read symbols least significant bit first, followed by literals in sample
order. For one-bit symbols, 1 means predicted and 0 consumes a literal.
For two-bit symbols, 0 means predicted, 1 adds one, 2 subtracts one and
3 consumes a literal. After each sample, including a literal, update the
slope from the last two decoded codes. Reject incorrect literal counts.

If the host negotiates mask 31, 63, 127 or 255, the MCU can shrink a compressed body again.
These formats all start with a 64-byte repeat mask and use the least
significant bits first. Bit zero of the mask must be clear. Unused high bits
of the final byte are zero. The MCU keeps the FPGA encoding unless the
replacement is strictly smaller.

* 4 and 5 keep the repeat mask. Send the minimum literal as one byte, then
  all literal offsets from that minimum using 2 or 4 bits respectively.
* 6 packs first differences with exactly one absolute sample. After the
  repeat mask send the initial code, then one bit for each later non-repeat
  sample. Zero increments the code and one decrements it, modulo 256.

Predictor 7 requires mask 63, 127 or 255. For a raw bank, compare 36
samples against lags from 1 to 128 and penalize long prefixes. Stop
scoring each candidate once its cost reaches the current best. The
MCU retains raw bytes whenever packing would take 512 bytes or more.
At D ≥ 8, an analog step bank of at least 280 bytes that did not fit a
group can also try this encoding. Reconstruct in the unused queue slot
after the producer head and compare against delta or sparse packing.
Only a smaller lag representation wins. The receiver uses the same
decoder for both cases.

1. Read the one-byte lag L, then P literal samples, where P is L rounded
   up to a multiple of eight. Each prediction uses the code L positions
   earlier in this same block.
2. The remaining G = (512 - P) / 8 groups each hold eight residuals.
   Read ceil(G / 2) bytes of widths in group order, low nibble first.
   Each width W is 0 through 8. An unused high nibble must be zero.
3. For each group read W bytes. Unpack eight W-bit tokens least significant
   first. Width zero predicts all eight exactly. Map even tokens to half
   their value and odd tokens to minus half their rounded-up value.
   Add the signed residual to its prediction modulo 256.

With mask 127 or 255, bit 7 can compact predictors 0–6. Expand this layer
before decoding the predictor. Each bit in the leading presence map (LSB
first) represents one mask byte. A set bit consumes the next byte after
the map. A clear bit supplies 0x00 for predictors 1 and 2 (16-byte map)
or 0xFF for the others (8-byte map). Copy the remaining literal section
unchanged. A raw block or lag predictor cannot carry this bit.

Encoding 15 (mask 255 only) uses all four selector bits. Keep predictor
1's 128-byte symbol plane and initial absolute sample. For each later
symbol 3, read the next variable-length code from the remaining bitstream.
The table shows bits in consumption order, least significant bit first
within each byte. Apply deltas modulo 256 to the preceding decoded sample.

| Bits in read order | Meaning |
| --- | --- |
| 00, 10 | +2, −2 |
| 010, 011 | +3, −3 |
| 1100, 1101 | +4, −4 |
| 111 | Read eight more bits as an absolute sample |

The encoder attempts this only at D ≥ 4, only on step blocks of at least
155 bytes and only keeps a shorter result. The decoder requires exact
length and zero pad bits. Encoding 15 never carries a sparse mask.

Reject invalid lags, masks, widths, lengths and unnegotiated formats.
The shortest valid lag body is 41 bytes (57 including A5 header and CRC).

### A6 grouped data

At D=2 use up to six binary or ternary banks for quiet inputs. At D=5…11
use up to two predictive banks for noisier inputs. Every bank preserves
all eight bits. The session, absolute index and CRC occupy the same
positions as A5. Index bits 0–1 flag loss before the group. Bits 4–7
encode the bank count minus one. Bits 2, 3 and 8 must be zero.

Each bank starts with a base byte B and a type byte E.

**Binary banks** use E as an exception count (0–9), followed by a
64-byte plane containing the least significant bit of every ADC code
in sample order, LSB first. For each bit b the ordinary code is
`B + (b XOR (B & 1))`. The next E little-endian words contain the index
(bits 0–8) and the upper seven bits of the original code (bits 9–15).
Replace those upper bits at the indicated indices. Require strictly
increasing indices, an exact length and a valid CRC for the whole group.

**Moving-pair banks** require format mask 11, 27 or 59 and E = 0x21…0x32.
Start with B ≤ 254. After the same low-bit plane as binary banks, read
E − 0x20 bytes of changes. Start the previous index at zero. Indices must
increase strictly within 1…511. Each change moves the pair [B, B+1] by
a distance d, beginning at the indicated sample. The next code is either
B−d or B+1+d. Their low bits differ, so the bit plane selects exactly one.
Move B down by d or up by d accordingly. Reject movement outside 0…254.

| First byte t | Index | Distance |
| --- | --- | --- |
| 1…127 | Previous index + t | 1 |
| 128…255 | Bit 0 of t is index bit 8, followed by the low index byte | 1 + ((t >> 1) & 63) |
| 0 | Next two bytes are a binary exception word | For the recovered code X, move B to X−1 if X > B, otherwise X |

Require the shortest representation. The zero prefix only applies to
moves larger than 64. Each bank starts afresh. With more than 18 bytes
of changes the encoder keeps the original FPGA block for A5 packing.

**Packed moves** require mask 27 or 59. Use the same base, low-bit plane
and direction rule. E = 0x50 + the number of nibbles (1…36). Read each
byte low nibble first and require zero padding in the last high nibble.
For each change, read one prefix nibble p followed by any extra bits
in little-endian order. Use the shortest applicable form.

| p | Extra bits | Change |
| --- | ---: | --- |
| 0…3 | 0 | Gap p+1, distance 1 |
| 4…5 | 0 | Gap 1, distance p−2 |
| 6 | 4 | Gap 5 plus the next nibble, distance 1 |
| 7…14 | 8 | Absolute index with bit 8 from (p−7) & 1, distance 1 + floor((p−7)/2) |
| 15 | 16 | Binary exception word, distance above 4 |

The MCU probes eight evenly spaced samples to choose between byte and
nibble tokens. That probe never discards data. The encoder still checks
all samples. A conventional bank can carry at most 18 bytes of moves.

**Sparse parity planes** require mask 59 and E = `0x81`. Byte 2 contains
the move length in nibbles (bits 0–6, 1…64) and the parity fill (bit 7,
0 for `00`, 1 for `FF`). Bytes 3–10 form a 64-bit little-endian bitmap.
Start with 64 copies of the fill byte. For each set bit, starting at
the lowest, read one literal and replace that byte of the parity plane.
A literal must differ from the fill. Require fewer than 55 literals so
the extra control byte and bitmap cost less than the omitted bytes.
Read the packed moves as above, with the same padding, index and rail
checks. The entire bank must still fit in 84 bytes. The savings can pay
for additional moves without increasing the maximum USB frame size.
If neither representation fits, the MCU retains the original FPGA
block for A5. A6 validation covers every bank before any is delivered.

**Ternary banks** use E = `0x80` and require mask 3, 11, 27 or 59. Read a 64-bit
little-endian presence map, then one nonzero byte per set bit. Each byte
marks which of the corresponding eight samples differ from B. Read one
sign bit per marked sample in order, packed LSB first. A 1 means B+1,
a 0 means B−1. All other samples equal B. Require zero padding at the
end of the signs, no wrap at 0 or 255, at most 128 deviations, and at
most 84 bytes total per bank. A constant bank takes just 10 bytes.
The encoder checks that the sum of absolute deviations equals the number
of low-bit changes. A sample further than one code away forces another
encoding, so a spike cannot disappear into the sign map.

**Predictive banks** require format mask 4. E is the total bank length
in bytes (130…252). B is sample zero. For samples 1…4 predict the previous
value. After that use the last five reconstructed codes a…e (newest first)
and predict `floor((5a + 2b + 3c − d − e + 4) / 8)`. Add the signed error
modulo 256. The table shows bits in transmission order, LSB first within
each byte. Extra bits form an unsigned index, low bit first. Sign 1 means
negative.

| Prefix | Extra bits | Sign bit | Residual |
| --- | ---: | --- | --- |
| `00` | 0 | No | 0 |
| `10` | 0 | No | +1 |
| `01` | 0 | No | −1 |
| `110` | 0 | Yes | ±2 |
| `1110` | 0 | Yes | ±3 |
| `111100` | 8 | No | Signed byte outside −12…12 |
| `111110` | 0 | Yes | ±4 |
| `111101` | 1 | Yes | ±(5 + index) |
| `1111110` | 1 | Yes | ±(7 + index) |
| `1111111` | 2 | Yes | ±(9 + index) |

Decode exactly 511 residuals. Reject extra bytes, short codes, nonzero
padding or an escape for a value in the direct table. The MCU tries this
format on first-difference FPGA blocks with at least 220 stored bytes.
It retains the original for further A5 packing if the attempt fails.

The encoder flushes before a gap, control reply, ordinary DATA or STOP.
The receiver validates the full group before publishing individual
512-sample blocks. A lost group does not affect decoding of later groups.
The full group spans 491.52 µs at 6.25 MS/s.

The MCU computes the CRC after SPI and any second packing step. Use the
known FPGA test sequence to check SPI integrity independently.

STATE bytes 14–15 hold the estimated raw ADC zero times 256, little-endian,
for live analog DC only. Older firmware and unavailable references send
zero. Older clients ignore these two bytes. DATA frames, playback and raw
recordings are unchanged. The JSONL session header includes the optional
`factoryZero` in raw counts. Manual overrides affect only the live display.

Send CAPS first, then START with a fresh nonzero session ID, a supported
range (0–9) and coupling (DC 0 or AC 1). Sources are analog 0 (default),
FPGA 1, MCU 2, transport margin 3, FPGA runs 4 (bitmap), FPGA triangle 5
(prediction) and packed ramp 6 (MCU lag). Format 1 means unsigned CH1.
Mode 0 means return to the physical menu, 1 waiting, 2 live and 3 error.
Modes 4, 5 and 6 mean loading, restoring and image error.
STATE acknowledges START, STATUS and STOP. Reason 0 means normal operation,
1 means local stop, 3 timeout and 4 FPGA setup or input error. New V2
builds distinguish 5 (block header or transfer failure), 6 (implausible
sequence jump) and 7 (unrequested prediction codec). Older builds and
V1 use reason 4 for all FPGA errors. A retry of a live
START with the same ID and configuration is idempotent. Allow one outstanding
request. The PC requests STATUS every 500 ms. Config equals the session ID
because input settings are fixed until disconnect.

A2 DATA has a 24-byte header and CRC-32/ISO-HDLC over that header and the samples.
Flags 1, 2 and 4 mean source loss, MCU queue loss and generated data.
A raw A2 packet is 545 bytes with framing, about 266.1 kB/s at D=50.
A5 adds 21 bytes per 512 decoded samples. The on-screen ratio divides
delivered sample bytes by DATA bytes, including that overhead. It excludes
control messages and USB bus overhead.
The receiver uses source indices to measure missing intervals, independently
of transport sequence numbers. Diagnostic counters are never added to those
gaps. A reset or lost cable cannot establish the exact length of an unknown
tail. C and C# check both the [legacy frame](../../firmware/tests/fixtures/stream.hex)
and [compact frames](../../firmware/tests/fixtures/stream_compact.hex).

## Files and audio

A `.u8` file contains only received sample bytes. Its `.jsonl` companion
records the session, range, coupling, source, UTC start, starting sample index, offsets and source
positions, explicit gaps and close reason. The header stores clockHz, divisor, protocol, profile and rate. Budget
900 MB/hour at 250 kS/s or 22.5 GB/hour at D=2, plus the index.
At 250 kS/s, for 5,000 missing samples the graph breaks and audio advances through 20 ms of
silence. No synthetic data reaches the raw file. Long outages rebuffer.
The disk queue is independent. A disk failure ends recording and reports the
error while allowing live monitoring to continue.

```sh
python3 scripts/check_ch1_recording.py capture.u8 --continuous
```

The checker verifies offsets and the generated pattern when applicable. It
rejects an incomplete index or a truncated raw file. Omit `--continuous` to
inspect a file with known gaps. The monitor counts losses from stream
start. The index covers only the time from the recording's `start` to
its final `next` position. A gap before you press Record can therefore
appear only in the monitor totals.

For a known square wave, [measure frequency, duty and edge timing](ch1_response.md#continuous-square-waves)
directly from the saved ADC samples.

Audio uses a DC blocker and a 128-phase low-pass resampler to 48 kHz.
The 192 taps at 250 kS/s scale with the source rate.
A small playback-rate correction tracks the sound card. The source ring aims
for 115 ms plus WASAPI buffering. Verify overall delay independently.

## Rate qualification

Select **FPGA test**, a manual sample rate and the consumers you want to test.
**Run benchmark** prompts for the report folder. Choose 30 seconds for a
quick check, 10 minutes for investigation or 30 minutes for qualification.
Playback opens the configured Windows output at zero volume. Keep the plot
visible during a plot test. The app writes a benchmark JSON report and,
with disk enabled, reopens and verifies the raw file and index after STOP.

| Test | Include disk | Trace | Listen |
| --- | --- | --- | --- |
| Recording | Yes | No | No |
| Live display | No | Yes | No |
| Playback | No | No | Yes |
| Combined | Yes | Yes | Yes |

Only a passing 30-minute V2 FPGA pattern test enables a higher Auto rate.
Auto matches the machine, serial, COM port, firmware build, app build,
recording drive and audio endpoint. A passing combined test covers its
subsets. Results live in `%LOCALAPPDATA%/OpenScope/qualified.json`.
If USB topology changes without changing the COM port, qualify again.
A rate stays fixed for the session, including recording. Enabling more
consumers can change the qualification warning. Disconnect to change rate.
The generated pattern verifies the digital path. It cannot verify analog
bandwidth, the input channel, or the delay through a speaker.

## Dual-image bench results

Short USB checks on one 2C53T used the Windows receiver, raw files, offscreen
WPF rendering and muted WASAPI. Each test was shorter than one minute.
None qualify Auto. Durations refer to the measurement interval and exclude
connection setup and shutdown. Recording starts after the link opens.

| Source | Requested rate | Observation |
| --- | ---: | --- |
| FPGA raw test | 961.538 kS/s | Disk, plot and playback each passed for 4 s. Combined passed for 11 s. |
| FPGA raw test | 1041.667 kS/s | Receiver alone sustained about 980 kS/s. MCU queue overflow, 97,280 samples lost in 3 s. |
| FPGA triangle | 6.25 MS/s | Combined, 12 s, 75,179,520 samples received and verified on disk, including two tag wraps. |
| Open CH1, AC, range 0 | 2.083 MS/s | Combined, 19 s, 39,686,144 received and 39,666,688 recorded. No gaps. |
| Open CH1, AC, range 0 | 2.5 MS/s | Combined, 19 s, 47,796,736 received and 47,572,992 recorded. No gaps. |
| Open CH1, AC, ranges 7, 8 and 9 | 6.25 MS/s | Combined, 11, 14 and 11 s respectively. Verified 225,595,904 recorded samples across three files with no gaps. |
| FPGA triangle | 4.167 MS/s | Combined, 23 s, 96,325,120 received. Verified 95,872,512 recorded bytes against the pattern. |
| Open CH1, AC, range 8 | 4.167 MS/s | Combined, 26 s, 108,533,248 received. Verified the file length and index for 108,495,872 recorded bytes. |

### D=2 with a driven input

With a 10× probe on ESP32 GPIO18, DC coupling and range 7, a 10 kHz
square wave occupied roughly five ADC counts. On one short run the
previous Windows receiver delivered 3.79 MS/s and lost samples to the
USB queue. Moving-pair grouping reduced the average DATA cost from about
137 to 79.5 bytes per 512 samples. A ten-second combined run at 6.25 MS/s
verified 62,715,904 samples on disk without gaps or playback underruns.
The file contained 100,347 rising edges with spacings of 624…626 samples.
A linear fit gave 10,000.195 Hz and the measured duty was 49.98%.

The same range passed at 1 kHz with the combined workload and at 10 kHz
with 25% duty and recording alone. At 20 kHz, the average cost rose to
86.4 bytes and the USB queue lost 1,399,808 samples in three seconds.
Range 9 also lost samples at 10 kHz. Range choice affects analog resolution
and compressibility. Choose the sensitivity you need before testing the
rate. A different signal or more noise can exceed the link capacity.
Offline replay through the C encoder and Windows decoder matched all
28,727,808 samples in 56,109 eligible banks. This tests reconstruction
separately from live USB throughput.

In two later five-second runs with the same firmware, 10 kHz at 50%
duty and the combined workload, mask 11 used 84.3 bytes per bank and
missed 1,460,736 samples. Mask 27 used 79.2 bytes and verified 31,317,504
samples with no gaps or playback underruns. The recorded edges gave
10,000.194 Hz and 49.98% duty. The runs used separate live inputs, so
noise can affect the comparison. At 20 kHz and 75% duty, throughput
rose from 4.89 to 6.06 MS/s with recording alone. Both runs had gaps.
Offline checks of the updated encoder and decoder matched 44,106,240
recorded samples and 19,526,656 synthetic samples.

The next build folds eight parity bits together and lets queued A5 and
A6 frames share a 64-byte USB packet. Control replies stay separate.
On a later combined test at 6.25 MS/s, 10 kHz at 50% duty recorded
37,642,752 samples and 20 kHz at 90% duty recorded 25,145,856 samples.
Both files passed the length and index checks with zero gaps or audio
underruns. On the 20 kHz file a hysteretic count (arm ≤ 130, rise ≥ 132)
gave 80,468 edges at 312 or 313 samples apart and a 20,000.387 Hz fit.
Duty cycle affected compressibility. In the same session
10 kHz at 25% duty lost 1,730,048 samples, and 20 kHz at 75% duty
lost 1,536 samples with recording alone. Check the loss counters even
if the monitor shows a stable frequency.

#### Sparse parity replay

In 2,432,125 blocks from 63 saved analog files (up to 80,000 blocks
per file), mask 59 fit 2,375,201 blocks in A6, up from 2,340,460 for
mask 27. No previously eligible block grew. Counting only the blocks
that fit both formats, the mean bank size fell from 75.15 to 74.10
bytes before group headers. This comparison reconstructs the FPGA
delta bodies in software. It excludes any gaps already in the files.

In a separate C-to-Windows replay, 104,819,200 recorded samples and
19,526,656 synthetic samples in eligible banks matched byte for byte.
The firmware and Windows tests share a two-bank test vector with both
fill values and changes at both ends of the parity map.

On the 2C53T at 6.25 MS/s, range 7 and 10×, the same firmware
accepted both masks. Each run used a separate ESP32 GPIO18 capture.
The PC recorded, plotted and processed audio with the output muted
except at 40 kHz, where it only recorded. The table shows USB data
bytes per 512 received samples and the missing sample count.

| Input | Duty | Seconds | Bytes, 27 → 59 | Missing, 27 → 59 |
|---|---:|---:|---:|---:|
| 10 kHz | 25% | 4 | 82.4 → 78.3 | 443,904 → 230,400 |
| 20 kHz | 90% | 4 | 77.9 → 77.7 | 0 → 3,584 |
| 20 kHz | 50% | 3 | 86.1 → 80.8 | 891,904 → 351,232 |
| 30 kHz | 25% | 3 | 105.8 → 86.6 | 4,203,520 → 2,335,232 |
| 40 kHz | 75% | 3 | 107.1 → 103.5 | 4,341,248 → 3,894,784 |

With mask 59 and the combined workload, 1 kHz and 10 kHz at 50%
duty recorded 18,830,336 and 31,413,760 samples respectively without
gaps or audio underruns. At 20 kHz and 75% duty, two blocks were
lost in three seconds. Short runs depend on analog noise and USB
scheduling. Smaller banks alone cannot guarantee continuous capture.

### Earlier rate experiments

An early D=2 test dropped 5,120 samples in 6 s, in bursts about 0.5 or
1 s apart. Moving diagnostic stack scans out of the timer task allowed the
12 s test to pass without changing watchdog deadlines. The sparse triangle
used 77 bytes per 512 samples, or about 940 kB/s.

On range 8, the open input originally needed 100.7 bytes per block at D=2.
With an 81.92 µs block period that would require 1.23 MB/s, beyond the
measured USB budget. A6 binary packing still lost 516,096 samples in 6 s.
Allowing ternary banks brought the three tested ranges down to 68–71 bytes
per block including framing. A few tests still lost a single bank on the
FPGA side. Instrumentation showed the worst delays on whole-second ticks,
when both software timers and the idle key timeout ran together. In a
streaming boot the display task now services battery and status once per
second. The idle key wait avoids the health timer tick. Key interrupts and
health deadlines are unchanged. In the 14 s range 8 test the maximum
reported read and packing times fell from 462 and 471 µs to 273 and 307 µs.
Those are separate maxima. The eight FPGA banks absorb short stalls.

At the most sensitive setting (range 0), the ADC showed significantly
more variation. Before encoding 15, D=9 passed and D=8 lost 179,712
samples in 3 s. The MCU encoder reduced the wire size in a replay of
6,092,288 samples from 4,183,009 to 2,819,530 bytes. Windows decoded every
sample exactly. The live D=6 run used about 1.01 MB/s, close to the limit.
Different input noise or USB scheduling could cause gaps even at D=6.

At D=5 the same delta format lost 583,168 samples to queue overflow
in 3 s. The first five-tap encoder kept the queue empty but missed
2,642,432 samples at the FPGA in 5 s. The optimized encoder uses two
dual multiply-accumulates, four selectors per iteration, a constant-time
code lookup and 16-bit writes. Replaying 25,993,216 samples at three rates
gave identical encoded bytes and exact Windows reconstruction. The 19 s
live check crossed a tag wrap and used 19,147,385 DATA bytes for
47,796,736 samples, about 205 bytes per bank. At 2.5 MS/s this leaves
less than 2% headroom against the measured USB limit.

To test periodic compression offline, we simulated FPGA encoding from
the first 512 usable samples of 710 archived scope records, with A5
framing and grouping disabled. Comparing lag against large step banks
and widening the lag search reduced total DATA bytes from 230,994 to
218,812. Of the 451 raw banks, the different search picked a larger
encoding 51 times. Another 1,812 records held out from tuning took
537,706 bytes, down from 557,018. The Windows decoder matched every
input sample in both sets. These are size comparisons on recorded
signals, not a live throughput test. A 6 s packed ramp test through
the revised MCU lag search passed at 1.389 MS/s with 8,377,856 recorded
samples and no gaps.

The earlier D=3 triangle used 117 DATA bytes per 512 measurements including A5 framing.
The quiet input averaged 99.4 bytes. At D=3 a block arrives every 122.88 µs.
A raw A5 block takes 533 bytes, so this rate would need 4.34 MB/s on a
poorly compressible waveform. Measured USB DATA throughput saturated near
1.02 MB/s. The firmware maintains the requested sample clock and reports
whole lost blocks when the queue fills. The receiver never silently changes
the recording rate.

Before secondary MCU packing the open input lost 1,387,520 samples in 3 s
at D=3, with no FPGA drops. A replay of 11,289,088 recorded codes through
the C packer and Windows decoder reproduced every byte. This check covers
transport and decoding. Neither an open input nor an FPGA test waveform
establishes analog bandwidth or externally driven signal performance.

### Driven CH1 transport measurements

Short tests with GPIO18 square waves, a 10× probe, range index 4,
DC coupling and the dual-image build gave the results below. The
combined runs recorded raw samples, rendered the Windows trace and ran
audio with the volume muted. Every listed recording passed the index
and sample count check, with zero missing samples and no audio underruns.
These are examples of input-dependent throughput, not automatic rate
qualifications. DATA bytes include framing.

| Input | D | MS/s | Recorded samples | DATA bytes/sample |
|---|---:|---:|---:|---:|
| 10 kHz | 3 | 4.167 | 20,954,112 | 0.221 |
| 100 kHz | 5 | 2.500 | 7,542,784 | 0.402 |
| 1 MHz | 8 | 1.563 | 4,744,704 | 0.409 |

The last row tests transport above Nyquist. For a 1 MHz signal, D=6
(2.0833 MS/s) passed a separate three-second receive-only test, with
little margin below Nyquist. In other receive-only runs the MCU queue
dropped samples at D=2, 4 and 5 for 10 kHz, 100 kHz and 1 MHz respectively.
The FPGA reported no source losses during those runs. At 10 kHz, changing
duty to 10% or 90% also passed at D=5.

### ADC input timing

Several early open-input captures had isolated excursions concentrated near
a group sum of 1,024. To check for this, take the first four million
samples of each range 0 recording. Select samples whose neighbors differ
by less than five codes and whose neighbors' mean is within five codes
of 1,024 / D. Count deviations from that mean greater than 45 codes.

| Setup | Direct pins into adder | Registered input |
| --- | ---: | ---: |
| D=6, DC | 6,714 / 454,278 | 0 / 466,054 |
| D=8, AC | 9,927 / 480,870 | 0 / 503,258 |

Registering the ADC before the adder eliminated the observed cluster.
Routing also changed, so the exact cause remains unconfirmed. Away from
that boundary the D=6 test still had 23 excursions over 45 codes. The
firmware keeps them all. The FPGA testbench drives values across the
carry boundary and changes the pins between valid samples. It compares
every divisor against independently accumulated reference values.

### PC workload

For 12,288 blocks, formatting the recording index into a stack buffer
reduced median write time from 19.86 to 10.20 ms on the test PC and
allocated about 1.23 MB per run, down from 2.99 MB. The five timed runs
followed one warmup. The raw file length and index entries matched the original.
These short measurements include OS buffering.

The Windows plot follows compositor refreshes up to 60 Hz while visible.
Each refresh picks the latest records. The serial reader, disk and audio
paths operate independently. The monitor reports FPGA and USB queue
losses separately from the sample index gap count. Hover over the sample
counters for the peak queue and maximum SPI, packing and USB intervals.

The Windows plot draws a min/max envelope per pixel for dense records and
uses a vector trace at close zoom. A 1130 × 760 offscreen replay of the
same raw pattern dropped from 81.6 to 10.7 ms per render over 30 frames.
These times measure the test PC and exclude display scanout.

For fast signals the Windows frequency estimator fits rising edges. It
tries falling edges if ringing spoils the fit. Strongly anticorrelated
samples require agreement in both directions. At frequencies above
one eighth of the sample rate the monitor checks competing harmonics
on up to 1,024 samples. This can reject ambiguous narrow pulses. It
cannot distinguish a true alias. The upper reporting limit is 45% of
the sampling rate and does not specify instrument bandwidth.

For small signals the fit trims the outer 2.5% at each end of the
amplitude histogram before setting a threshold. A weak fit needs at
least five rising edges, more than eight samples per cycle and at least
17% of the AC energy at the fitted fundamental. This can reject narrow
pulses. The trigger reuses the fitted threshold without changing samples.
On replay, 2,000 windows of 32,768 samples from five ESP32 recordings
at 1 and 10 kHz all returned the expected frequency and a rising lock.
All 400 windows from a quiet input stayed unlocked with no reading.

Replay of 355 archived ESP32 records per channel through 40 MHz yielded
710 readings within 0.14% of the generator's reported rate. There was no
independent frequency standard.
Estimates above 40 MHz have only synthetic test coverage here.

For single and paired scope snapshots, a reusable bitmap draws every
sample segment. Replaying a paired 40 MHz record offscreen at 1130 × 760
took 11.24 ms per render over 30 frames, down from 124.51 ms for the
paired vector trace. On the archived sweep, 470 individual channel records
contained at least 16 cycles. The phase consistency checks enabled folding
on 286 of these, including the 40 MHz test. The rest retained time order.

The shell now wakes on CDC completions. A short pair of tests with the
125 MS/s setting delivered 200.3 distinct CH1 snapshots/s and 199.5 distinct
CH1+CH2 pairs/s over USB. Each record held 1,024 samples per channel,
including the skipped first sample. Adjacent snapshots have dead time.
The monitor keeps one request in flight while records change and backs
off after four duplicates. Over 3.45 s including startup and offscreen
WPF rendering, the paired viewer logged 390 unique records (previously
168), with no malformed pairs. The records/s indicator counts distinct
capture IDs. It measures neither display FPS nor continuous sample rate.

A later two-channel recording at timebase 00, with both inputs open, wrote
389 distinct paired rows with zero missing commits and zero queue drops.
A separate reader recovered 795,894 usable bytes. Each channel contributed
1,023 samples per capture at 125 MS/s, about 8.18 µs of data. The mean
interval between arrivals was 6.65 ms, about 154 kS/s per channel received.

For the continuous recorder, a local disk replay checked the complete
index and test sequence of 12,288 banks (6,291,456 samples). The old
reader took 103–123 ms. A buffered index scan and repeating pattern
table reduced this to 5–6 ms. These timings use a warm file cache.
Reformatted rows still take the general JSON validation path.

One startup returned zero throughout the slow CH1 record despite a valid
image marker, changing direct ADC codes and live fast capture. Reloading
the same image restored CH1. The root cause is unknown. The new startup
check exercises RAM independently of input voltage. It passed on installation,
on entry to streaming and on return. Both channels then produced nonconstant
records at slow and fast rates. This check does not exercise the analog
frontend, fast RAM or every path through the instrument logic.

## Earlier single-image native-rate results

On one 2C53T and Windows PC, D=14 was the fastest native rate that passed
the short trials. The 39-second combined run crossed the 16-bit FPGA tag
wrap. The receiver checked 34,863,616 samples and the file checker verified
34,844,160 after recording began. STOP reconciled the exact final position.
No malformed frames, pattern errors, audio over/underruns or gaps occurred.
These are **candidates for manual validation**. The test rendered WPF
offscreen and opened a real Windows audio endpoint with gain set to zero.
Foreground presentation, long-term stability, analog accuracy, wired audio
latency and visual tearing remain unverified.

| FPGA pattern workload | D=14, 892.857 kS/s | Missing at D=13, 961.538 kS/s (3 s) |
| --- | --- | ---: |
| Raw disk | 5 s, verified 4,493,312 bytes | 3,584 |
| Trace | 5 s, 47 offscreen renders | 14,336 |
| Audio | 5 s, 235,680 output samples | 5,120 |
| Combined | 39 s, 436 offscreen renders | 4,608 |

At D=13 most drops were MCU queue losses. The trace trial also lost
512 source samples. At D=12 the MCU generator and FPGA pattern each
delivered about 958–959 kS/s against a request for 1,041.667 kS/s.
Both filled the 14-slot data queue. The MCU +20% test at D=16 passed
at 937.5 kS/s. A separate D=14 open-input analog check verified 3,601,408
file bytes with no gaps. An old V1 client still received the FPGA pattern
at 250 kS/s. Suppressing host heartbeats stopped V2 after about 3 s.

### Original single-image decisions

* Keep the hardware CRC with a startup check against the reference.
  A 536-byte body took 1,364 cycles versus 36,939 for the reference in
  the combined run. Keep the interrupt-driven USB pump and join queued V2
  DATA boundaries. Peak queue occupancy was five in the 39-second run.
* Keep SPI3 body DMA and zero-wait placement of the interrupt, scheduler
  and packet code. Before relocation and stream compiler tuning the MCU
  test delivered about 784 kS/s under overload and combined 781.25 kS/s
  lost samples. The final guest used 585,012 bytes, with 2,304 bytes
  between the reserved RAM end and the stack top. The FPGA used 1,780 of
  2,304 LUTs and all four block RAMs. Timing checks passed at 151/84/71 MHz
  for fast capture, SPI and slow capture respectively.
* This first build used raw transport. The combined bitmap prototype passed simulation and
  decoder tests but failed physical placement. No compression speedup was
  measured. Its extended 0x31 header requires explicit codec negotiation.
  That FPGA sent fixed-size banks without SPI CRC.
* Keep consolidated LCD startup and one RAMWR window for contiguous DMA
  rows. The DMA shadow regression compared 668,928,000 pixels. A board
  check took 7.775 ms to fill 53,760 pixels and 6.661 ms for a raw write.
  The scope returned to scanline lock after streaming with zero LCD DMA
  faults. One scanline probe error was recorded during the transition.
* Keep SPI2 DMA as a read-only diagnostic (`flash readbench` in Meter).
  Eight 128-byte reads matched byte for byte, taking 305,108 cycles against
  423,241 polled. Streaming bypasses the W25Q. Firmware verification needs
  fresh reads, so normal flash operations and caching remain unchanged.
* The CAN simulator and shared DMA ownership tests passed. A live CAN bus,
  analog measurements and a cold power cycle need separate checks.

Short CH1-only AUTO captures on the same board, with leads disconnected,
used the same two timebases. Accepted captures and displayed records are
separate counters. Values are deltas over approximately 2.3 seconds.

| Timebase sample rate | Accepted/s before → after | Displayed/s before → after |
| --- | --- | --- |
| 5 MS/s | 124.08 → 199.48 | 57.70 → 58.67 |
| 125 kS/s | 47.76 → 54.32 | 47.76 → 48.67 |

## Earlier V1 results

On one 2C53T, the Windows receiver recorded 2,027,008 consecutive analog
samples in about 8.1 seconds with the input disconnected. It also checked
6,277,632 consecutive FPGA pattern samples over 25.11 seconds with offscreen
rendering, muted audio and raw recording enabled. The MCU-only margin test reached
300 kS/s. A longer MCU pattern run marked one missing 512-sample block
(2.048 ms) with the MCU queue-loss flag. Continuous operation can have gaps.
The playback path ran muted. Analog response, input levels and end-to-end
latency remain unmeasured.

## Manual bench acceptance

Keep automated hardware checks under one minute. For longer manual tests:

1. Run MCU test for ten minutes. Check counts, errors and STOP under load.
   Test the extra 20% margin separately.
2. Run FPGA test with rendering, audio and recording on for at least 30 minutes.
   Check the index, pattern, losses, underruns and actual duration. Exactly
   1,800 nominal seconds at D=50 correspond to 450,000,000 samples. Use source
   indices for block-aligned endpoints.
3. Verify CH1 identity, clocks, frequency response, clipping and aliases with
   independent known analog signals. Compare a test pulse and wired PC output
   on an independent recorder. Report median and p95 delay with the device used.
4. Force a short stall, an overflow, a disconnect, a wrong-device reconnect,
   and a disk error. Check that the retained data and gap markers agree.
   Repeat menu entry and OK from running and stopped scope states. Recheck
   both channels, trigger and timebase after returning.
