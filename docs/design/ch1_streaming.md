# Continuous CH1 streaming (experimental)

Choose **MENU → USB Streaming**. The same FPGA image handles normal
acquisition and continuous CH1. **OK** stops streaming and returns to the
mode picker. Use the `guest-stream` build and the Windows receiver. The
instrument enumerates as USB serial. The receiver can play CH1 through
the PC's default audio output.

The instrument still defaults to the scope. Entering Multimeter selects the
requested function on the meter chip, as in `guest-coldtrace-meter`. Allow a
few seconds for the reading to settle. Leaving restores the scope input ranges.
This guest disables the signal generator because its DAC supplies the
CH1 offset reference. Use an external signal source for analog checks.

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

The target is 250,000 unsigned 8-bit CH1 samples/s, with 100–200 ms of total
wired playback delay. Short hardware runs reached the target rate. See the bench results below.
The raw recording contains the FPGA's 250 kS/s output, before audio processing.
A 50-point boxcar attenuates some out-of-band signals but does not prevent all
aliases. The 48 kHz resampler cannot undo aliases already present at 250 kS/s.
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

The two test sources feed a repeating digital pattern. **MCU test** skips the
FPGA, **FPGA test** exercises block transfer and **MCU +20%** checks transport
headroom at 120% of the requested rate without audio or recording. None tests the analog front end.

## Reproduce the build

Use a Linux checkout with LF line endings for the FPGA and embedded build.
Install the normal [OpenScope dependencies](../../README.md) and follow the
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
embedded design and unit recovery files before a separately authorized update.
Do not install the bootloader, option-byte files or a DFU image. A unit that ran
the stock FPGA design may need a full power cycle including removal of USB
power. Switching via the menu after that does not reprogram the FPGA.

**Startup on Boot** saves Scope or Meter in the dedicated 2 KiB internal
flash page at `0x080FF800`. The selection changes only after readback succeeds.
The streaming build keeps other settings in RAM. Its W25Q write policy allows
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

* The existing acquisition task owns SPI3. At a transaction boundary the menu
  takes it into the streaming loop. Other clients cannot park it via
  `fpga_acq_pause`. The usual scope state stays in RAM. Exit restores the
  analog path and timebase and requests a fresh capture.
* The FPGA runs CH1 on IOR1A, with bit 7 from IOR1B. At 12.5 MS/s it averages
  consecutive groups of D readings, rounding to the nearest integer.
  D ranges from 50 down to 12. The uniform output rate is exactly
  12,500,000 / D S/s relative to the FPGA clock. For example D=25 gives
  500 kS/s. Changing D changes the averaging window and noise bandwidth.
  No sample repetition or fractional clock division is used.
  The two halves of the normal CH1 RAM hold 512 codes each.
  Write D to register 0x35 while stopped. Reset defaults to D=50.
* SPI register 0x30 selects normal (0), analog (1) or pattern (3). The
  0x0E diagnostic read at offsets 14–15 returns 53 01 hex. This replaces
  the first of four retired PLL frequency counters. The oscillator count
  and window, lock flags and normal trigger diagnostics remain available.
  The native build omits the optional ADC pad masks to fit the FPGA.
  Diagnostic bytes 4–7 and 11 return 0x80 placeholders.
* A low PC0 means a complete bank is ready. EXINT0 wakes the reader, which
  also checks the level. SPI opcode 0x31 clocks 520 bytes, starting with
  `counter C3 31 D3 tagLo tagHi 00 00`. Early chip release preserves the bank.
  Acknowledge only at the last bit. Synchronize ownership toggles in each
  direction. Never write into a bank being read.
* The FPGA advances its 16-bit block tag even on overflow. Extend modulo
  65,536 on the MCU. Reject implausible jumps and stop on a 500 ms source
  timeout, well before a complete tag wrap. Bank time ranges from 2.048 ms down
  to 491.52 µs. The MCU reads the eight prefix bytes, then uses DMA1
  channels 1 and 2 at 60 MHz SPI3 for the body. The task waits for
  completion before publishing the slot. CAN has exclusive ownership
  during its session. The DMA controller mapping is restored on exit.
* A 16-slot frame ring leaves one slot empty and reserves one for control.
  Fourteen data slots cover 28.7 ms at D=50 and 6.88 ms at D=12. Keep draining the FPGA if the ring fills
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
to discover V2. A V1 reply or an older device rejecting this probe permits
a V1 session at D=50 only. The receiver checks the negotiated divisor,
session ID, source, coupling, range and codec before it accepts samples.

| Command | V2 payload changes |
| --- | --- |
| A0 | Replace rate with clock Hz. Append codec mask u8, count u8, D values (one byte each), build token u32. |
| 31 | Require source, append D u8 and allowed codec mask u8. |
| A1 | Append clock Hz u32, D u8 and codec mask u8. |
| A2 | Count always 512 decoded samples. Flag 0x08 selects bitmap storage. CRC covers the header and stored bytes. |
| 35 | Request counters with session u32. |
| A4 | Eleven u32 fields in the order below. |

The counter snapshot contains session, blocks drained, maximum SPI or
generation cycles, maximum packing cycles, peak queue occupancy, compressed
blocks, endpoint busy attempts, maximum USB completion gap in cycles,
joined packets, CRC cycles and reference CRC cycles. CPU clock is 240 MHz.
The receiver asks for counters after live STATE responses. The counters
can trail the final STATE. Use the latter for exact sample reconciliation.
V2 may combine the end of one frame and start of another in a USB packet.
Parse the envelope across arbitrary USB read boundaries.

The production codec mask is 1 (raw). The optional mask 3 permits a
64-byte bitmap followed by literal bytes. Bit i (LSB first) repeats the
preceding code. Bit zero must be clear. Use raw for 448 or more literals.
There is no predictor across blocks. The MCU computes the CRC after SPI.
Use the known FPGA test sequence to check SPI integrity independently.

STATE bytes 14–15 hold the estimated raw ADC zero times 256, little-endian,
for live analog DC only. Older firmware and unavailable references send
zero. Older clients ignore these two bytes. DATA frames, playback and raw
recordings are unchanged. The JSONL session header includes the optional
`factoryZero` in raw counts. Manual overrides affect only the live display.

Send CAPS first, then START with a fresh nonzero session ID, a supported
range (0–9) and coupling (DC 0 or AC 1). Sources are analog 0 (default),
FPGA 1, MCU 2 and transport margin 3. Format 1 means unsigned CH1.
Mode 0 means return to the physical menu, 1 waiting, 2 live and 3 error.
STATE acknowledges START, STATUS and STOP. Reason 0 means normal operation,
1 means local stop, 3 timeout and 4 FPGA or input error. A retry of a live
START with the same ID and configuration is idempotent. Allow one outstanding
request. The PC requests STATUS every 500 ms. Config equals the session ID
because input settings are fixed until disconnect.

DATA has a 24-byte header and CRC-32/ISO-HDLC over that header and the samples.
Flags 1, 2 and 4 mean source loss, MCU queue loss and generated data.
The normal 512-sample packet is 545 bytes with framing, about 266.1 kB/s.
The receiver uses source indices to measure missing intervals, independently
of transport sequence numbers. Diagnostic counters are never added to those
gaps. A reset or lost cable cannot establish the exact length of an unknown
tail. The shared [test frame](../../firmware/tests/fixtures/stream.hex) is
checked by C and C#.

## Files and audio

A `.u8` file contains only received sample bytes. Its `.jsonl` companion
records the session, range, coupling, source, UTC start, starting sample index, offsets and source
positions, explicit gaps and close reason. The header stores clockHz, divisor, protocol, profile and rate. Budget
900 MB/hour at 250 kS/s or 3.75 GB/hour at D=12, plus the index.
At 250 kS/s, for 5,000 missing samples the graph breaks and audio advances through 20 ms of
silence. No synthetic data reaches the raw file. Long outages rebuffer.
The disk queue is independent. A disk failure ends recording and reports the
error while allowing live monitoring to continue.

```sh
python3 scripts/check_ch1_recording.py capture.u8 --continuous
```

The checker verifies offsets and the generated pattern when applicable. It
rejects an incomplete index or a truncated raw file. Omit `--continuous` to
inspect a file with known gaps.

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

## Native-rate bench results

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

### Implementation decisions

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
* Keep raw transport. The optional bitmap prototype passed simulation and
  decoder tests but failed physical placement. No compression speedup was
  measured. Its extended 0x31 header requires explicit codec negotiation.
  The production FPGA still sends fixed-size banks and has no SPI CRC.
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
