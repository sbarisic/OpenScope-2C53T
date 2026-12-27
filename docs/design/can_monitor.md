# Passive CAN monitor

**Status** — bench-tested with Classical CAN on the FNIRSI 2C53T. The scope has no CAN transmit, ACK or termination path. Classical CAN has passed isolated 1 Mbit/s stress tests. SWCAN has passed synthetic replay at both rates. Physical SWCAN and CAN FD still need testing, as does sustained reception on an acknowledged bus.

## Handheld controls

Open **MENU → CAN Monitor**. Resident OpenScope restarts into a dedicated CAN FPGA design. Leaving CAN restarts back to the mode picker. USB briefly disconnects on both transitions. The switch reloads volatile FPGA memory without reinstalling firmware or changing the update caches. Normal settings saves still apply. Legacy guest builds keep using the instrument design. A new session starts with differential input, automatic timing and a threshold estimated from the selected probe factors and zero references. The PC application and USB streaming are independent of this mode. History, filters and settings are kept in RAM until exit.

The four cells along the bottom align with MOVE, SELECT, TRIGGER and PRM. In the lists, they show the current view, frame details, active filters and input source. Frame details become available once a row is selected. In a frame, SELECT takes you back and PRM changes the byte format.

| Key | Action |
|---|---|
| MOVE | Switch between live IDs and history, newest first. |
| OK (RUN/STOP) | Freeze acquisition and both lists, or resume. In editors, confirm the selection. |
| Up / Down | Select a row. In details, move by a row of bytes. |
| Left / Right | Move by a page of records or by one byte in details. |
| SELECT | Inspect the chosen frame. A live ID continues to update. A history frame stays pinned. Press again to go back. |
| PRM | From a list, change input, threshold and timing. From details, cycle hex, decimal and binary. In setup and filter editors, go back without applying pending edits. |
| TRIGGER | Open filters. Left / Right or MOVE selects Display or Capture. |
| AUTO | Open statistics. Left / Right toggles receiver performance. AUTO returns to the list. |
| MENU | Cancel, go back or leave the session from a list. |

The top line shows the nominal CAN bus speed in kbps once Auto locks or you set a manual rate. The separate `FD` field shows the confirmed data rate in Mbps or `--` while unconfirmed.

In Live IDs, `dt (ms)` is the interval between the last two frames with the same ID and identifier width. For example, `0.255` means 255 microseconds between frames. A dash means there is no usable interval yet. Intervals under one second show three decimal places. Longer intervals use fewer decimals to fit the column.

Each row shows the latest payload and its length. F marks FD. The first eight bytes are visible in the list. A plus indicates more data and an asterisk indicates changes beyond byte 7. Detail offsets on the left are hexadecimal. The byte number at the bottom is decimal. History timestamps count acquisition time, excluding pauses. In History, `Time ms` shows elapsed milliseconds modulo 10,000,000. The detail timestamp shows microseconds modulo 2³².

Up to 256 distinct (format, ID) keys retain their original rows. FULL means new IDs have stopped getting live rows. Their valid frames remain eligible for history. History retains the last 512 matching records, replacing the oldest first. Both standard and extended identifiers keep their original width. A gap or resume starts a new timing segment.

Each filter allows 16 alternatives. An empty list passes everything. Select Add to start from the selected ID. MOVE changes identifier width, Left / Right selects a digit, Up / Down selects 0–F or X, and OK adds it. For example, `28X` selects 280–28F and `18DAXXXX` selects extended IDs 18DA0000–18DAFFFF. OK on a rule removes it. Display filtering hides rows in both views without deleting anything. Capture filtering applies only to future history entries. The live table continues to count all valid traffic.

## SWCAN and GMLAN

On resident OpenScope, press **PRM** from the list. With **Source** highlighted, press **LEFT** once from the default differential input to select **SWCAN (CH1)**. Press **OK** to apply. Entering or leaving the preset resets the timing and threshold selections. Match the probe factor to CH1 in scope mode first. See the input precautions below.

| CH1 preset on the device | Extended frame in the host UI test |
|---|---|
| ![SWCAN preset with timing and voltage thresholds](../screenshots/can-sw-preset.png) | ![Simulated GM priority, parameter, reserved and source fields](../screenshots/can-sw-example.png) |

**Timing.** Auto searches only 33.333 and 83.333 kbps. Select either manually for isolated frames. The preset accepts Classical CAN and uses a rising dominant signal with hysteresis centered near 2 V. Range selection reserves headroom for high-voltage wake pulses. The voltage estimates depend on probe settings and calibration.

**Wake.** The top row counts candidate high-voltage bursts independently of traffic, filters and CRC. The dedicated FPGA (`CA 03`) compares CH1 against a second threshold near 8 V, programmed through register `0x35`. Zero disables it. At least 128 consecutive samples above or at that threshold (10.24 µs) set byte 6 bit 3 of the bank header. A pulse can straddle banks. Consecutive flagged banks count once. A complete unflagged bank re-arms detection. Pausing and resuming starts a new detection segment. The total persists until session reset or exit. AUTO shows the full count.

This is a voltage observation. Transients may trigger it, missing banks can hide events, and it cannot establish that an ECU woke up. The thresholds are engineering estimates informed by the [NCV7356 electrical and timing specifications](https://www.onsemi.com/download/data-sheet/pdf/ncv7356-d.pdf). No SWCAN transceiver or wake transmitter is present.

**GM fields.** SELECT shows a [GMLAN interpretation](https://media.distrelec.com/Web/Downloads/_m/an/WS510-CAN-CANFD_eng_man.pdf#page=11) for extended Classical frames captured with this preset. Priority uses bits 28–26 (decimal), parameter ID 25–13, reserved 12–8 and source 7–0 (hex). For example, `18DA1234` displays `Pri 6  PID 06D0  Rsv 12  Src 34`. This interpretation assumes GMLAN without identifying the protocol or assigning vehicle-specific meanings. The raw ID remains available. Ordinary CAN and standard IDs retain their normal display.

## USB diagnostics

The instrument's USB serial console stays available in CAN Monitor.
It accepts the following commands while the monitor owns acquisition.
The binary scope and meter protocols stay disabled. Use a separate,
isolated bench for USB testing. Both probe grounds share the USB return.

| Command | Result |
|---|---|
| `can status` | Session state, fault, nominal lock in bit/s, totals, thresholds, errors, queue use and most recent bank tag. |
| `can live 0` | First live ID, frame flags, DLC, length, occurrence count, segment, timestamp in hexadecimal 12.5 MHz ticks and payload in hex. |
| `can history 0` | Most recent retained frame. Increase the zero-based age to walk backward. Pause before paging for a stable list. |
| `can bank` | Last consumed bank as 520 hex-encoded bytes. The console expands runs to MSB-first packed decisions and normalizes the header. Available only while running. |
| `can headers` | First 32 raw 8-byte SPI headers since start or resume, concatenated in hex. Bytes 4 and 5 are the little-endian bank tag. |
| `btn auto` | One handheld key press. The other button names also work. Repeated presses in a single command are blocked. |
| `screen dumpbin` | LCD snapshot for scripts/screenshot.py. The console waits for the current draw to finish and holds the display through the snapshot. Reception continues. |
| `can reset` | Clear the session in RAM, including history, input, timing and filters. Restart in automatic differential mode without a reboot. |
| `can exit` | Return to mode selection from any CAN page. |

For an end-to-end screenshot check, run `python3 scripts/screenshot.py can.png --port PORT --verify-trailer`. The client checks the selected rectangle, byte count and CRC both before and after the pixel transfer. Omitting the flag retains compatibility with older devices that only send the first checksum.

States 0 through 5 mean off, entering, running, stopped, fault and leaving. State 6 is a transient session clear.
Faults 0 through 5 mean none, FPGA version, input setup, DMA or packet
integrity, timeout and memory. Frame flag bits 0 through 5 identify
extended ID, remote request, FD, BRS, ESI and ACK respectively. Bit 6
marks frames received under the SWCAN preset. For extended SWCAN frames,
`can live` and `can history` prefix the usual output with a GM field line.
`can status` reports `input=3`, the raw `wake_level` and `wakes` in SWCAN.
The
monitor reports an observed ACK. It never drives either CAN line.

## Input and timing

Use the [project's CAN measurement guidance](../../modules/automotive/can_bus_waveform.json) and verify the bench reference and termination before any hookup. Use battery power with USB disconnected from the scope for bus tests. Differential decoding is digital subtraction of two ground-referenced inputs. It provides no isolation. Neither ground clip belongs on a data wire.

| Input | Probe setting | Initial dominant criterion |
|---|---|---|
| CH1 − CH2 | Matched factors, CH1 on CAN-H and CH2 on CAN-L | Difference above about 0.9 V |
| CH1 or CH2 on CAN-H | Corresponding channel factor | Above about 3 V |
| CH1 or CH2 on CAN-L | Corresponding channel factor, select **below** | Below about 2 V |

These are starting estimates for conventional high-speed CAN signaling. A slow rate preset alone does not establish physical compatibility with a different bus. Match the scope's probe factors to the probes first. The firmware selects DC coupling, chooses a range for headroom and uses a four-count hysteresis band. A missing zero reference falls back to nominal ADC center. Manual thresholds are raw counts, or a difference in counts for differential mode. CLIP latches until the next acquisition segment. Check the analog waveform and probe settings if it appears.

### Editing input settings

PRM opens a draft. Up/Down chooses a row and Left/Right changes it. The arrow marks the selection. The active input and band below the settings stay unchanged until you apply the draft.

- On **Threshold**, SELECT switches between Auto and Manual. The Auto estimate uses the draft source, polarity and probe factor. Entering Manual starts at the estimate. Left/Right adjusts by one count. Stepping below 3 or above 252 returns to Auto.
- **AUTO** restores just the highlighted threshold, nominal rate, FD data rate or sample point. SELECT also restores a manual timing field to Auto. Source and polarity have no Auto value.
- **MOVE** resets all four to Auto while preserving source and polarity. SWCAN fixes the threshold and skips unsupported rows.
- **OK** or **TRIGGER** applies the draft and restarts reception, retaining history and rules. **MENU** or **PRM** cancels.

Outside the SWCAN preset, Auto tests 10, 20, 33⅓, 50, 83⅓, 100, 125, 250, 500 and 1,000 kbit/s using bounded parallel parsers. Two valid frames at distinct start times confirm a nominal rate. Until then the first frame stays private. Manual nominal timing can show a single frame. Silence preserves lock. Eight consecutive rejected attempts or 1,024 falling edges without an accepted frame restart automatic search.

Classical CAN supports base and extended data and remote frames. ISO CAN FD supports both identifiers, DLCs 0–15, ESI and up to 64 bytes. Without BRS the entire frame stays at nominal speed. With BRS the decoder tries 1 and 2 Mbit/s, switching at the BRS sample point and returning at the CRC delimiter. Two consistent switched frames confirm the data rate. Auto starts at 80% and can retry 75%, 87% and 70% on subsequent frames after a failed switch. Manual timing allows 60–90%. The same sample fraction applies to both phases. Sparse or unusual traffic may require manual timing. Non-ISO FD and higher switched data rates are outside this build.

Invalid frames do not occupy history. Counters separate CRC, stuffing, format and missing-bank events. Failed rate guesses before nominal lock are excluded. ACK is recorded independently. A passive scope cannot provide a missing ACK. Error counters are receiver observations, not the transmitting node's error counters.

## Data path and budgets

The FPGA applies hysteresis to the selected inputs at 12.5 MHz. A one is recessive. Each SPI3 read contains an eight-byte header and 4,096 decisions spanning 327.68 µs. A 2 Mbit/s data bit spans 6.25 samples. DMA1 channels 1 and 2 move a fixed 520 bytes per transaction. Two FPGA banks feed a 28-slot MCU ring with 27 usable entries and a separate discard destination. The 16-bit sequence wraps every 21.47 seconds. A rejected packet breaks the decoder epoch. Three consecutive rejections, a DMA fault or a 100 ms stall stop reception.

The [dedicated FPGA](../../fpga/rtl/can_top.v) stores both packed bits and runs. It sends runs when fewer than 512 suffice. Dense banks fall back to packed bits. The decoder validates the expanded length before consuming a run list. With a locked nominal rate, it advances directly across constant levels. This saves CPU time without changing sample timing, CRC checks or SPI transfer length. `encoded` and `packed` count accepted banks in each format. `prime=1` indicates one cold-start rearm after a shifted SPI preamble, allowed only before the first accepted or rejected bank. The dedicated design uses the entire tag and never repairs a gap.

**Legacy guest only.** On the instrument image with CRC `C9AAA62C`, the first tags read `0 1 2 3 0 1 2 3 8 9 10 11` at the normal SPI speed. A 30 MHz check reproduced the first backward jump. The driver recognizes the initial five headers and checks the bank cadence before enabling the bit 2 workaround (`masked=1`). Only the expected next tag with that single bit missing gets repaired. A delay of two bank periods breaks continuity. A real set bit disables the workaround. Compare `repaired` with `rejected`, queue drops (`discard`) and decoder gaps (`gaps`) in `can status`. The sample payload and CAN CRC checks are unchanged.

The acquisition task owns SPI, the parser and the shared memory lease. The display task renders changed 320 × 16 strips. The input task and USB console queue key events. A session uses 95,248 of 99,840 shared bytes on ARM, including history, live rows, DMA buffers and a strip. Stop releases the hardware while retaining the session. Legacy exit restores the previous FFT or persistence owner. Resident exit resets the MCU and discards the session. The CAN monitor makes no calibration or configuration flash writes.

At 240 MHz the gross budget is about 78,643 MCU cycles per bank. The performance screen shows peak SPI and decode durations in cycles, queue high water, discarded reads and known missing banks. SPI and decode can overlap. Stack and heap minima are sampled at stop. Overflow requires investigation even if the decoder later resynchronizes.

### Payload decoding

Once the nominal rate is locked and there is a single active parser, the decoder keeps timing, de-stuffing and the selected CRC in local variables across payload runs. A valid run holds at most five consecutive equal bits and can cross at most one byte boundary. The general parser handles the last data bit, malformed runs, search and rate changes. The host tests compare all parser state after each bank in 4,800 additional clean and disturbed replays.

The [ARM profiler](../../scripts/profile_can.py) counts instructions inside `cr_bank` on synthetic back-to-back traffic. The table shows medians over eleven banks after four warm-up banks, with standard identifiers. Both builds use the dedicated FPGA packet format.

| Nominal / data (kbit/s) | Payload | Before payload loop | With payload loop |
|---|---:|---:|---:|
| 1,000 Classical | 8 | 25,540 | 24,250 |
| 500 / 1,000 FD | 64 | 54,466 | 21,018 |
| 500 / 2,000 FD | 64 | 94,904 | 42,375 |
| 1,000 / 2,000 FD | 64 | 104,676 | 45,819 |
| 1,000 / 2,000 FD | 0 | 59,707 | 61,120 |

Empty FD frames skip the payload loop and cost slightly more in this build. The initial rate search can exceed 150,000 instructions per bank. Instruction counts exclude interrupts, display work and bus stalls. They cannot establish sustained CAN FD throughput on hardware.

In an alternating 2 Mbit/s FD payload, four bits occupy exactly 25 samples. Dense banks use packed samples. The decoder recognizes the four possible placements of a seventh sample among three six-sample runs. It checks phase, edge count, stuffing and payload bounds before advancing four bits and their CRC together. Any other pattern follows the transition parser. Another 2,048 timing and corruption trials compare the entire state after each bank.

For 64 bytes of `55` at 1 / 2 Mbit/s, median instructions per bank fell from 125,468 to 23,802. For `AA` they fell from 125,887 to 24,685. Acquisition still reached 241,579 instructions during warm-up. These two patterns exercise the optimized path heavily. Other packed traffic, including noise, can cost more.

## Text rendering

The monitor uses DejaVu Sans Mono in 8 × 16 cells with four bits of coverage per pixel. Each changed row blends the normal and highlight inks against the active RGB565 background. The lookup tables require 64 bytes of temporary stack space. The 6,016-byte font stays in flash and is shared with the LCD fault screen.

The scope, meter, generator and menus use six variable-width font sets. They retain the original layout metrics. The small, medium and large fonts store two coverages per byte for direct access to FFT columns. Resident OpenScope omits blank rows above and below each glyph and restores them as transparent pixels during drawing. Numeric and unit fonts use runs of up to 16 pixels per byte. The meter compares the old and new RGB565 colors and sends contiguous runs of changed pixels. Transparent overlays use the closest color available in the existing 16-color LCD shadow. USB captures from the shadow have lower color precision than the physical panel.

The generated tables are checked in. Run `python3 scripts/generate_ui_fonts.py` to rebuild the six variable-width sets with Pillow and DejaVu Sans and Sans Mono. The generator reads character order, line height, widths and advances from `scripts/ui_font_metrics.json`. The fixed-cell font is generated separately. To regenerate the fixed-cell font, run `python3 scripts/generate_can_font.py` with Pillow and DejaVu Sans Mono installed, or supply the path to the regular TTF as the first argument. Keep the [font notice](../../firmware/src/fonts/LICENSE-DejaVu.txt) with distributions.

## Reproduce the offline checks

The FPGA testbench drives both ADC inputs, crosses zero and exercises both hysteresis boundaries. It checks clipping on CAN-L alone, reads at 15, 30, 60 and 62.5 MHz in simulation, verifies the 511/512-run encoding boundary and replays traffic through SPI at 60 MHz. Hardware uses 60 MHz.

Run in the configured Linux build environment from the repository root.

```sh
make -C firmware test-can-listen test-fft-compact
make -C firmware can-rtl-check
bash fpga/build.sh --can
# Only when replacing the routed CAN image. The checked-in header uses
# zopfli 0.4.3. Omit --zopfli to regenerate using the Python standard library.
python3 scripts/boot_asset.py fpga/out/can.fs firmware/src/drivers/can_payload.h --can --zopfli
python3 firmware/tests/test_boot_assets.py fpga/out/can.fs
make -C firmware guest-instrument RESIDENT=1 DISPLAY_PIPELINE=1 CAN_LISTEN=1
# Linked Cortex-M4 replay with Python Unicorn and the preceding can-rtl-check outputs
python3 scripts/compare_can_rtl.py firmware/build-resident/firmware.elf firmware/build
# Optional decoder instruction counts for back-to-back frames
python3 scripts/profile_can.py firmware/build-resident/firmware.elf
# Legacy instrument and streaming guest
bash fpga/build.sh
make -C firmware guest-stream
# Optional comparison without the monitor
make -C firmware guest-stream CAN_LISTEN=0 BUILD_DIR=build-nocan
```

Set `CAN_SHOTS` to an existing absolute directory for PPM screens, or `CAN_LOG` to an absolute path for optional replay of a standard 11-bit Classical candump log. Replay reconstructs the physical bit stream at 500 kbit/s from IDs and payloads. Original edge timing and checksums are unavailable in that format.

The four `tests/fixtures/can_bench.txt` rows contain ID in hex, extended flag, payload and one 4,096-decision bank from `can bank` in hex. Each was captured separately on the isolated 1 Mbit/s bench. The host checks both packed and run decoding on those same samples. It also compares 1,400 fragmented or damaged synthetic cases against the general parser, including the complete state after each bank.

The 100 wire fixtures use output from [Pierre Molinaro's independent generators](https://github.com/pierremolinaro/canfd-plugin-for-saleae-logic-analyzer/tree/e74bb6b49885bb27f8741849553e73fefcefb11a). Each line uses 0/1 for nominal bits and 2/3 for data-phase bits. The C tests specify the expected identifiers, formats and payloads independently. The driver harness exercises the production state machine with simulated registers. It cannot verify peripheral wiring or service time.

| Offline check | Result |
|---|---|
| ADC stimulus through simulated CAN FPGA, SPI and production decoder | The host and linked Cortex-M4 tests each matched all 102 frames and timestamps across 105 encoded banks and one packed noise bank. Includes ISO FD at 2 Mbit/s, loss of lock and reacquisition at 250 kbit/s with 1 Mbit/s data. |
| All ten nominal rates, 16 sample offsets, Classical and ISO FD including both switched rates | 21,120 cases passed |
| 500 kbit/s and switched 2 Mbit/s where applicable, ±1,000 ppm and alternating ±10 ns edge displacement | 3,200 cases passed. This is a tested envelope, not a maximum. |
| Damaged frame followed by a good frame, and interrupted frame followed by a good frame | 100 of each recovered |
| Corsa log reconstructed as Classical wire frames | 219,168 matching IDs, lengths and payloads |
| DMA queue saturation, two discarded banks, stop while busy, timeout and restore | Simulated driver passed |
| FPGA stream, hold, fast and slow acquisition | Passed. Timing checks reported 190 / 86 / 70 MHz for fast / SPI / slow. |
| ARM guest | 734,860 bytes in the original CAN build, 736,380 with differential meter refresh. The image limit is 757,760 bytes. Stack vector, reset, EXINT0, DMA IRQ and both embedded bitstream copies verified. |

## SWCAN replay and Classical CAN regression

Build `71A732D8` passed the 102-frame Classical and FD replay. At each SWCAN speed the simulated ADC pins drove three extended frames, including a high-voltage start pulse. Both the host decoder and linked Cortex-M4 code recovered three matching IDs and payloads and one burst. Separate FPGA tests cover a 127-sample spike, a 128-sample pulse, a pulse across a bank boundary, a held level and disabled detection.

The physical 2C53T loaded the preset, selected range 8 with 1× CH1 and reported zero wake events on the idle CANable. Back in differential mode, all ten Classical rates from 10 to 1,000 kbps matched the test ID and payload. CH1 and CH2 separately passed 125, 500 and 1,000 kbps. An extended frame at 500 kbps kept the ordinary CAN detail view. There were no dropped or rejected banks. Some bursts showed a stuffing error between the last live poll and the post-stop poll. This isolated adapter had no ACK peer. No physical SWCAN signal was available.

![500 kbps differential test with per-ID intervals on the handheld](../screenshots/can-sw-regression.png)

## Classical CAN bench results

![Handheld CAN Monitor showing both test payloads at 500 kbit/s](../screenshots/can-bench-500k.png)

### Dedicated image

OpenScope CRC `07671D1A` ran on a 2C53T with 1× probes on CAN-H and CAN-L and an isolated LS_CANable v2.1. With no ACK peer, each request produced repeated attempts. These tests measure decoder load and loss at the bank boundary. They cannot establish a frame delivery ratio against independent traffic.

| Live extended frames at 1 Mbit/s | Standard frame in binary |
|---|---|
| ![Rolling history of extended ID 15555555](../screenshots/can-1m-history-extended.png) | ![ID 123 showing the eight payload bytes in binary with no ACK](../screenshots/can-1m-binary.png) |

Automatic differential lock passed at all ten presets. Both single-channel inputs passed at 125, 500 and 1,000 kbit/s. Other checks covered standard and extended IDs, remote requests, lengths 0–8, rate changes, manual sample points, thresholds, pause, filters, 256 live rows and 512 history entries.

For ID `555`, each eight-byte payload began with the indicated number of `55` bytes followed by zeros. The same 1 Mbit/s bench and approximately 1.05-second measurement window were used for each row. Block loss is discarded banks divided by the observed sequence advance.

| Leading 55 bytes | Earlier build | Dedicated image | New peak queue / 27 |
|---:|---:|---:|---:|
| 0 | 0% | 0% | 2 |
| 2 | 0% | 0% | 2 |
| 3 | 3.98% | 0% | 3 |
| 4 | 7.31% | 0% | 3 |
| 6 | 14.34% | 0% | 3 |
| 8 | 20.52% | 0% | 4 |

The eight rate transitions returned a matching rate and fresh frames within 57.5 ms of local echo. This time includes USB polling.

The extended ID `15555555` with eight `55` bytes stressed the identifier path too. An early dedicated build lost 4,822 banks by the last active poll. The locked parser now handles successive runs without going back through rate selection on each edge. In the 31-second repeat the scope counted 214,903 attempts with zero gaps or discarded banks. Peak queue occupancy was 3 of 27. All six rolling-history captures had matching header, payload and trailer CRCs.

Two 30-second runs at 1 Mbit/s accepted 235,869 and 235,289 attempts on ID `123`. Both crossed a sequence wrap without a missing bank, discard or tag repair. All 512 retained payloads matched after each run. Ten captures during navigation passed screenshot CRC checks in the second run. Two further checks of rolling history at 500 kbit/s and 1 Mbit/s matched both CRCs. Eight cropped images matched the same pixels in a frozen full-screen capture. In a separate 64-burst test the scope counted 54 stuffing errors and one CRC error in stop intervals. Counters did not rise during startup or steady traffic. Stopping this adapter can truncate a frame. Keep these counters visible.

The host regression ends each of 100 reference bit patterns at every bit boundary and follows idle bus time with a complete frame. Of 15,818 endings, 1,494 were already indistinguishable from complete transmissions with or without ACK. The remaining 14,324 produced exactly one parser error each (13,858 stuffing, 143 CRC, 323 form). Every following frame decoded correctly. This shows how an interrupted transmission can produce those errors. It cannot identify where a particular physical burst ended.

Across the three final histories, each with 512 matching records, consecutive start bits were 1,595–1,597 samples apart for the standard ID and 1,807–1,809 for the extended ID. At the nominal 12.5 MHz decision rate that averages about 7,830 and 6,913 attempts per second respectively. These last 511 intervals per run show no doubled spacing. They cover only the retained windows.

### Earlier shared image

The resident OpenScope build with CRC `28C3DA9A` received short bursts from a USB-only LS_CANable v2.1 using two 1× probes in differential mode. Each fresh session started with automatic timing. ID `123` carried `11 22 33 44 AA 55 00 FF` and ID `456` carried `43 41 4E 00 55 AA FE 01`. The console returned both payloads at every speed. There was no ACK-capable peer. The counts include repeated transmissions of each test frame.

| Auto lock | ID 123 | ID 456 | Peak queue out of 27 | Missing banks |
|---|---:|---:|---:|---:|
| 125 kbit/s | 206 | 202 | 2 | 0 |
| 250 kbit/s | 413 | 404 | 2 | 0 |
| 500 kbit/s | 827 | 809 | 2 | 0 |
| 1 Mbit/s | 1,654 | 1,616 | 5 | 0 |

No CRC errors, format errors, discarded reads or capture gaps were reported. The stuffing counter rose once per burst. During a separate 1 Mbit/s check it rose between the last in-burst read and the first read after controller reset. The 500 kbit/s session crossed a tag wrap without a gap. Remote statistics, screenshots, live IDs, history, pause, resume and exit worked over USB.

## Physical acceptance still open

Sustained reception with an ACK-capable peer still needs testing. Use an independent receiver to compare frame order, identifiers, DLC, data and relative timestamps over a common interval. Include a run longer than 22 seconds for tag wrap. Repeat with the three input configurations, inspecting frames and stopping and resuming. Record gaps, queue depth, peak service times and memory margins.

Validate FD separately using a verified FD-capable source, ACK-capable peer and independent receiver on a controlled bench. Include mixed frames, extended IDs, 64-byte payloads and sustained switched traffic. Require matching frames and no unexplained loss before claiming continuous 2 Mbit/s support.
