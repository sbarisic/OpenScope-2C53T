# Passive CAN monitor

**Status** — bench-tested with Classical CAN on the FNIRSI 2C53T. The scope has no CAN transmit, ACK or termination path. CAN FD and sustained reception still need a reference-bus comparison.

## Handheld controls

Open **MENU → CAN Monitor**. A new session starts with differential input, automatic timing and a threshold estimated from the selected probe factors and zero references. The PC application and USB streaming are independent of this mode. History, filters and settings are kept in RAM until exit.

| Key | Action |
|---|---|
| MOVE | Switch between live IDs and history, newest first. |
| OK (RUN/STOP) | Freeze acquisition and both lists, or resume. In editors, confirm the selection. |
| Up / Down | Select a row. In details, move by a row of bytes. |
| Left / Right | Move by a page of records or by one byte in details. |
| SELECT | Inspect the chosen frame. A live ID continues to update. A history frame stays pinned. Press again to go back. |
| PRM | From a list, change input, threshold and timing. From details, cycle hex, decimal and binary. |
| TRIGGER | Open filters. Left / Right selects Display or Capture. |
| AUTO | Open statistics. Left / Right toggles receiver performance. AUTO returns to the list. |
| MENU | Cancel, go back or leave the session from a list. |

Live rows show the most recent payload, integer Hz from the last two timestamps and the length. A dash means no usable interval. F marks FD. The first eight bytes are visible in the list. A plus indicates more data and an asterisk indicates changes beyond byte 7. Detail offsets on the left are hexadecimal. The byte number at the bottom is decimal. History timestamps count acquisition time, excluding pauses. The list shows milliseconds modulo 10,000,000. The detail timestamp shows microseconds modulo 2³².

Up to 256 distinct (format, ID) keys retain their original rows. FULL means new IDs have stopped getting live rows. Their valid frames remain eligible for history. History retains the last 512 matching records, replacing the oldest first. Both standard and extended identifiers keep their original width. A gap or resume starts a new timing segment.

Each filter allows 16 alternatives. An empty list passes everything. Select Add to start from the selected ID. MOVE changes identifier width, Left / Right selects a digit, Up / Down selects 0–F or X, and OK adds it. For example, `28X` selects 280–28F and `18DAXXXX` selects extended IDs 18DA0000–18DAFFFF. OK on a rule removes it. Display filtering hides rows in both views without deleting anything. Capture filtering applies only to future history entries. The live table continues to count all valid traffic.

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
| `can bank` | Most recently consumed FPGA packet as 520 hex-encoded bytes, including its 8-byte header with the corrected tag. Available only while running. |
| `can headers` | First 32 raw 8-byte SPI headers since start or resume, concatenated in hex. Bytes 4 and 5 are the little-endian bank tag. |
| `btn auto` | One handheld key press. The other button names also work. Repeated presses in a single command are blocked. |
| `screen dumpbin` | LCD snapshot for scripts/screenshot.py. Display updates wait during the transfer. Reception continues. |
| `can exit` | Return to mode selection from any CAN page. |

States 0 through 5 mean off, entering, running, stopped, fault and leaving.
Faults 0 through 5 mean none, FPGA version, input setup, DMA or packet
integrity, timeout and memory. Frame flag bits 0 through 5 identify
extended ID, remote request, FD, BRS, ESI and ACK respectively. The
monitor reports an observed ACK. It never drives either CAN line.

## Input and timing

Use the [project's CAN measurement guidance](../../modules/automotive/can_bus_waveform.json) and verify the bench reference and termination before any hookup. Use battery power with USB disconnected from the scope for bus tests. Differential decoding is digital subtraction of two ground-referenced inputs. It provides no isolation. Neither ground clip belongs on a data wire.

| Input | Probe setting | Initial dominant criterion |
|---|---|---|
| CH1 − CH2 | Matched factors, CH1 on CAN-H and CH2 on CAN-L | Difference above about 0.9 V |
| CH1 or CH2 on CAN-H | Corresponding channel factor | Above about 3 V |
| CH1 or CH2 on CAN-L | Corresponding channel factor, select **below** | Below about 2 V |

These are starting estimates for conventional high-speed CAN signaling. A slow rate preset alone does not establish physical compatibility with a different bus. Match the scope's probe factors to the probes first. The firmware selects DC coupling, chooses a range for headroom and uses a four-count hysteresis band. A missing zero reference falls back to nominal ADC center. Manual thresholds are raw counts, or a difference in counts for differential mode. CLIP latches until the next acquisition segment. Check the analog waveform and probe settings if it appears.

PRM opens a draft configuration. AUTO there resets threshold and timing. OK applies it and restarts reception, keeping retained history and rules. MENU cancels. Auto tests 10, 20, 33⅓, 50, 83⅓, 100, 125, 250, 500 and 1,000 kbit/s using bounded parallel parsers. Two valid frames at distinct start times confirm a nominal rate. Until then the first frame stays private. Manual nominal timing can show a single frame. Silence preserves lock. Eight consecutive rejected attempts or 1,024 falling edges without an accepted frame restart automatic search.

Classical CAN supports base and extended data and remote frames. ISO CAN FD supports both identifiers, DLCs 0–15, ESI and up to 64 bytes. Without BRS the entire frame stays at nominal speed. With BRS the decoder tries 1 and 2 Mbit/s, switching at the BRS sample point and returning at the CRC delimiter. Two consistent switched frames confirm the data rate. Auto starts at 80% and can retry 75%, 87% and 70% on subsequent frames after a failed switch. Manual timing allows 60–90%. The same sample fraction applies to both phases. Sparse or unusual traffic may require manual timing. Non-ISO FD and higher switched data rates are outside this build.

Invalid frames do not occupy history. Counters separate CRC, stuffing, format and missing-bank events. Failed rate guesses before nominal lock are excluded. ACK is recorded independently. A passive scope cannot provide a missing ACK. Error counters are receiver observations, not the transmitting node's error counters.

## Data path and budgets

The FPGA compares unaveraged inputs at 12.5 MHz. Each decision is one bit, packed MSB first, with recessive equal to one. Each 520-byte read carries 4,096 decisions and an eight-byte header. That gives 327.68 µs per bank and 6.25 samples per 2 Mbit/s bit. The two FPGA banks share the existing capture RAM. The MCU reads over SPI3 with DMA1 channels 1 and 2. A 28-slot ring has 27 usable entries plus a separate discard destination. Tags expose skipped blocks without joining partial frames. The 16-bit tag wraps every 21.47 seconds. A rejected packet breaks the decoder epoch. Three consecutive rejections, a DMA fault or a 100 ms stall stop reception.

On the instrument image with CRC `C9AAA62C`, the first tags read `0 1 2 3 0 1 2 3 8 9 10 11` at the normal SPI speed. A 30 MHz check reproduced the first backward jump. The driver recognizes the initial five headers and checks the bank cadence before enabling the bit 2 workaround (`masked=1`). Only the expected next tag with that single bit missing gets repaired. A delay of two bank periods breaks continuity. A real set bit disables the workaround. Compare `repaired` with `rejected`, queue drops (`discard`) and decoder gaps (`gaps`) in `can status`. The sample payload and CAN CRC checks are unchanged.

The acquisition task owns SPI, the parser and the shared memory lease. The display task renders changed 320 × 16 strips. The input task and USB console queue key events. A session uses 95,240 of 99,840 shared bytes on ARM, including history, live rows, DMA buffers and a strip. Stop releases the hardware while retaining the session. Exit also releases the pool and restores any previously active FFT or persistence owner. The CAN monitor makes no calibration or configuration flash writes.

At 240 MHz the gross budget is about 78,643 MCU cycles per bank. The performance screen shows peak SPI and decode durations in cycles, queue high water, discarded reads and known missing banks. SPI and decode can overlap. Stack and heap minima are sampled at stop. Overflow requires investigation even if the decoder later resynchronizes.

## Text rendering

The monitor uses DejaVu Sans Mono in 8 × 16 cells with four bits of coverage per pixel. Each changed row blends the normal and highlight inks against the active RGB565 background. The lookup tables require 64 bytes of temporary stack space. The 6,016-byte font stays in flash and is shared with the LCD fault screen.

The scope, meter, generator and menus use six variable-width font sets. They retain the original layout metrics. The small, medium and large fonts store two coverages per byte for direct access to FFT columns. Numeric and unit fonts use runs of up to 16 pixels per byte. The meter compares the old and new RGB565 colors and sends contiguous runs of changed pixels. Transparent overlays use the closest color available in the existing 16-color LCD shadow. USB captures from the shadow have lower color precision than the physical panel.

The generated tables are checked in. Run `python3 scripts/generate_ui_fonts.py` to rebuild the six variable-width sets with Pillow and DejaVu Sans and Sans Mono. The generator reads character order, line height, widths and advances from `scripts/ui_font_metrics.json`. The fixed-cell font is generated separately. To regenerate the fixed-cell font, run `python3 scripts/generate_can_font.py` with Pillow and DejaVu Sans Mono installed, or supply the path to the regular TTF as the first argument. Keep the [font notice](../../firmware/src/fonts/LICENSE-DejaVu.txt) with distributions.

## Reproduce the offline checks

Run in the configured Linux build environment from the repository root.

```sh
make -C firmware test-can-listen
bash fpga/build.sh
make -C firmware guest-stream
# Optional comparison without the monitor
make -C firmware guest-stream CAN_LISTEN=0 BUILD_DIR=build-nocan
```

Set `CAN_SHOTS` to an existing absolute directory for PPM screens, or `CAN_LOG` to an absolute path for optional replay of a standard 11-bit Classical candump log. Replay reconstructs the physical bit stream at 500 kbit/s from IDs and payloads. Original edge timing and checksums are unavailable in that format.

The 100 wire fixtures use output from [Pierre Molinaro's independent generators](https://github.com/pierremolinaro/canfd-plugin-for-saleae-logic-analyzer/tree/e74bb6b49885bb27f8741849553e73fefcefb11a). Each line uses 0/1 for nominal bits and 2/3 for data-phase bits. The C tests specify the expected identifiers, formats and payloads independently. The driver harness exercises the production state machine with simulated registers. It cannot verify peripheral wiring or service time.

| Offline check | Result |
|---|---|
| All ten nominal rates, 16 sample offsets, Classical and ISO FD including both switched rates | 21,120 cases passed |
| 500 kbit/s and switched 2 Mbit/s where applicable, ±1,000 ppm and alternating ±10 ns edge displacement | 3,200 cases passed. This is a tested envelope, not a maximum. |
| Damaged frame followed by a good frame, and interrupted frame followed by a good frame | 100 of each recovered |
| Corsa log reconstructed as Classical wire frames | 219,168 matching IDs, lengths and payloads |
| DMA queue saturation, two discarded banks, stop while busy, timeout and restore | Simulated driver passed |
| FPGA stream, hold, fast and slow acquisition | Passed. Timing checks reported 190 / 86 / 70 MHz for fast / SPI / slow. |
| ARM guest | 734,860 bytes in the original CAN build, 736,380 with differential meter refresh. The image limit is 757,760 bytes. Stack vector, reset, EXINT0, DMA IRQ and both embedded bitstream copies verified. |

## Classical CAN bench results

![Handheld CAN Monitor showing both test payloads at 500 kbit/s](../screenshots/can-bench-500k.png)

The resident OpenScope build with CRC `28C3DA9A` received short bursts from a USB-only LS_CANable v2.1 using two 1× probes in differential mode. Each fresh session started with automatic timing. ID `123` carried `11 22 33 44 AA 55 00 FF` and ID `456` carried `43 41 4E 00 55 AA FE 01`. The console returned both payloads at every speed. There was no ACK-capable peer. The counts include repeated transmissions of each test frame.

| Auto lock | ID 123 | ID 456 | Peak queue out of 27 | Missing banks |
|---|---:|---:|---:|---:|
| 125 kbit/s | 206 | 202 | 2 | 0 |
| 250 kbit/s | 413 | 404 | 2 | 0 |
| 500 kbit/s | 827 | 809 | 2 | 0 |
| 1 Mbit/s | 1,654 | 1,616 | 5 | 0 |

No CRC errors, format errors, discarded reads or capture gaps were reported. The stuffing counter rose once per burst. During a separate 1 Mbit/s check it rose between the last in-burst read and the first read after controller reset. The 500 kbit/s session crossed a tag wrap without a gap. Remote statistics, screenshots, live IDs, history, pause, resume and exit worked over USB.

## Physical acceptance still open

The six slower presets, single-channel inputs and sustained reception on an acknowledged bus still need testing. Use an independent receiver to compare frame order, identifiers, DLC, data and relative timestamps over a common interval. Include a run longer than 22 seconds for tag wrap. Repeat with the three input configurations, inspecting frames and stopping and resuming. Record gaps, queue depth, peak service times and memory margins.

Validate FD separately using a verified FD-capable source, ACK-capable peer and independent receiver on a controlled bench. Include mixed frames, extended IDs, 64-byte payloads and sustained switched traffic. Require matching frames and no unexplained loss before claiming continuous 2 Mbit/s support.
