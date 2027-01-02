# Wireless CH1 receiver

This experiment replaces the RS3 **instrument FPGA** with a continuous ADC → digital tuner → ESP32 → UDP path. The handheld must be in Oscilloscope mode, with GEN off. Its ordinary acquisition, display and generator features are unavailable with this image. Ignore the trace and scope measurements until you restore the regular instrument package. The RS3 apps and other three FPGA packages are unchanged.

Use only the verified [three-lane harness](../triple/README.md), including the short return on socket 5. Keep the two boards powered with separate supply rails. Only GPIO18 drives TCK. The other three ESP32 pins remain inputs. The diagnostic drives the clock only during a USB-authorized run. Do not mix with other sketches or pin mappings.

## Receive

From the repository root with Python 3 and pyserial, close any applications using these ports. After power-up select Oscilloscope on the handheld. The defaults are COM16 and COM18. Override with `--scope` and `--esp` as needed.

```powershell
$rx = 'tools/pad_probe/wireless/receive.py'
python $rx status
# Run join only if net=0. Enter the test LAN credentials in the local window.
python $rx join
# Check the complete chain using numbered samples instead of CH1.
python $rx capture --test --ms 5000
# Record 10 s of signed 8-bit I,Q at 500 k complex samples/s.
python $rx capture --hz 1500000 --out ch1.cs8 --log measurements.jsonl
# Keep streaming until Ctrl+C, forwarding raw interleaved I,Q to a local UDP client.
python $rx capture --hz 1500000 --ms 0 --forward 7355
```

Both USB cables are still needed for control. All sample payloads travel over Wi-Fi. The ESP32 joins a 2.4 GHz network in RAM only. Use a trusted LAN. The host starts the UDP flow to port 49170 with a fresh token. Traffic is unencrypted. `leave` disconnects the ESP32. `stop` parks the tuner from an idle control session. Ctrl+C drains the sender and stops the tuner. In indefinite mode the ESP32 also stops polling after five seconds without a USB heartbeat. If the host is killed mid-capture, run `stop` after the sender returns to idle.

Each local UDP datagram contains 720 complex samples, 1,440 bytes, no header. The optional file is created exclusively, in arrival order, with the same format. File and relay do not fill gaps or reorder samples. Check the JSON log before treating a recording as continuous. A non-clean run exits with status 2. One or two residual blocks at normal stop are excluded from the final full packets and counted in `tail`.

The tuner uses a nominal 12.5 MHz CH1 converter clock, a 32-bit phase accumulator, quadrature mixing and a third-order CIC decimator. `--hz` accepts 0 to 6,250,000. Output rate is 12,500,000 divided by `--div` (10 to 25, default 25). It is a sample rate, not a flat passband. No host equalizer or DC removal is applied. `--gain 0..3` selects four digital gains in factors of four before saturation. Start with 0 near DC, especially at 162 kHz where ADC offset can dominate the window. Default gain 1 was tested at 1.5 MHz. `clip_pct` estimates rail occupancy on a subsample. It does not measure ADC overload. Use the existing CH1 frontend settings. No antenna or station identification is required for these transport tests.

## Measurements on the 2C53T and ESP32-D0WD-V3

See [results.csv](results.csv) for the completed runs. The 80-slot prototype lost the network core's idle watchdog during an extended 781.25 kS/s run, which produced no completion record. The final 104-slot build includes periodic scheduling breaks and continuous heartbeat mode. This table uses the final build, core 0 sender and real CH1 data at 1.5 MHz. No external calibrated RF source was used. This validates data transport, not analog bandwidth, sensitivity or reception of a specific station.

| Divisor | k complex samples/s | Test time | Observed result |
|---:|---:|---:|---|
| 25 | 500 | 60 s | 41,666 packets, clean |
| 20 | 625 | 32 s | 27,777 packets, clean |
| 19 | 657.89 | 25 s + 60 s | 22,844 + 54,824 packets, clean |
| 18 | 694.44 | 25 s | 98 packets lost in ESP32 queue |
| 17 | 735.29 | 25 s | 874 packets lost in ESP32 queue |
| 16 | 781.25 | 30 s | 2,526 packets lost in ESP32 queue |
| 14 | 892.86 | 10.5 s | 2,365 packets lost in ESP32 queue |

The earlier image reached 1.25 MS/s at the FPGA but dropped 4,930 of 16,494 frames in the ESP32 queue. The 80 MHz pattern benchmark used generated shift-register data. The new dual-clock RAM path showed header and CRC errors at 80 MHz, so the installed receiver defaults to 40 MHz. At 40 MHz the independent pattern run passed 3,472 packets. A separate Ctrl+C test forwarded all 7,086 packets to a local UDP listener and saved 5,101,920 pairs at 125 kHz tuning with gain 0. Higher gain close to DC can clip heavily. The prototype's 162 kHz recording at gain 2 had about 56% of component values on the rails despite clean transport.

Use the 500 kS/s default for headroom. The fastest repeated clean setting was `--div 19` (10.526 Mbit/s payload). Its two windows had up to 94.87 ms playout lag. Allow at least 150 ms buffering as a starting point for live playback. These are short measurements on one LAN, not a long-term guarantee.

## Implementation and checks

* `build.sh wireless` uses the CH1 clock, oscillator table and mixer from `fpga/rtl/sdr_top.v` in a private copy. The instrument boot test writes a real ramp and reads it through the two-bank SPI RAM, followed by CH1 acquisition. The dedicated receiver reports E6 identity and accepts an E7 tuning command (big-endian phase increment, session byte, then test bit, two gain bits and five divisor bits).
* After CIC warm-up the FPGA writes 240 I/Q pairs per bank, with a 16-bit source sequence, its complement, session/config and CRC-16 (reflected A001, seed FFFF). Eight banks cross between unrelated clocks with toggle handshakes. If the next bank is still owned by the reader, the entire new block is dropped and the source counter advances. An incomplete read leaves the bank published.
* The ESP32 reads at 40 MHz in SPI mode 3. Two lanes carry data and the third carries parity. After an idle gap, a marker distinguishes available and empty banks. The ESP32 checks parity, sequence complement, session and CRC before queueing three blocks per packet. Initial backlog from tuning and network setup is drained before the measured interval. The 104-packet queue holds about 150 ms at 500 kS/s. Core 1 polls SPI. The default sender on core 0 yields every 32 packets to let the idle watchdog run. `--core 1` is an experimental control that lost FPGA samples under load.
* UDP header (little-endian `<II8H`) carries the run token, frame number, configuration, three bank numbers, three CRCs and a reserved word. The PC validates each bank. `gaps` counts skipped source blocks, `ring` discarded complete packets when the ESP32 pool is full, `drops` failed sends, and `missing` sent packets without a valid matching reception. `holes` counts sequence discontinuities observed at the PC. These diagnostics overlap. Do not sum them.
* `clean` requires duration, average pair rate within 0.5%, exact ordering, CRC and counts, and no loss or hardware errors. It allows socket retries that are recovered within the buffer. `gap_ms` is the largest interval between valid PC packets. `lag_ms` measures peak lateness from the first packet relative to ideal playout. Buffering at the PC is still needed.

## Reproduce the build

Use the repository's patched FPGA toolchain on Linux and Arduino-ESP32 3.3.5. Pass an existing output directory to the FPGA build. The simulation tests clock gaps, truncated transfers, both startup banks, CRC, known data, DC gain and deliberate FIFO overflow. The normal pin, timing, PLL and RS3 packaging checks run after simulation.

```sh
bash tools/pad_probe/build.sh /tmp wireless
arduino-cli compile -b esp32:esp32:d1_mini32 tools/pad_probe/wireless
python tools/pad_probe/wireless/test_receive.py
python tools/pad_probe/wifi_bench/test_bench.py
```

Record verified recovery copies first. Install the ESP32 receiver before the FPGA and verify `IQ1 idle pins=1`. Use the [RS3 single-component procedure](../../../docs/design/rs3.md) with the matching package set and only the instrument role. Restoring normal scope use requires reinstalling the previous instrument package. Leave the ESP32 parked in input mode throughout.

Tested FPGA seed 21, package SHA-256 `9ea0592a01f24b7d987bf77b11cf9ef8cffc31a9b98501fbbe10a1891cf86701`. ESP32 final application SHA-256 `460fb4df2fc2a95e7bde6a7f59c74b01c2b3ec233201d439ede06f0d5805484b`.
