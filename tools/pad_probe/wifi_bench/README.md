# ESP32 Wi-Fi uplink benchmark

This test measures payload delivered to a wired PC over a 2.4 GHz access point. It uses [the three-lane BA test FPGA and harness](../triple/README.md). It does not sample the ADC. The 80 MHz GPIO matrix configuration is experimental and beyond the documented rating. The host checks for the idle BA signature and GEN off before and after each bus test. Verify the wiring and device identities separately.

* **local** generates data from a reference block in RAM, with the SPI peripheral off and pins parked.
* **held** uses the same RAM block and initializes SPI, with no transfer. This separates bus setup from SPI data traffic.
* **fpga** clocks three input lanes at 80 MHz, checks the DMA bytes against a reference, then packs the three useful bits of each nibble. A fresh burst supplies eight packets. The ESP32 fetches more data on demand, so this measures forwarding with backpressure. An uninterrupted ADC stream would also need buffering and overrun counters.

Each frame has a four-byte run token, a four-byte sequence number and 1,440 useful bytes. The PC independently generates the expected PRBS data and checks every frame. The pattern repeats every eight frames, so this test cannot distinguish stale whole bursts with identical content. TCP uses the same frames in a byte stream.

## Running

Build with Arduino-ESP32 3.3.5 from the repository root in PowerShell.

```powershell
arduino-cli compile -b esp32:esp32:d1_mini32 --build-property "compiler.cpp.extra_flags=-I$((Resolve-Path tools/pad_probe/triple).Path)" tools/pad_probe/wifi_bench
```

Use a dedicated ESP32 with the verified input routing. Follow the [BA setup precautions](../triple/README.md) and retain original images for recovery. Install the ESP32 sketch first, check for `WB1 idle pins=1`, then install BA and select Oscilloscope with GEN off. Keep the short ground jumper and both USB supplies connected. No other probes or loads. Example with Python and pyserial

```powershell
$bench = 'tools/pad_probe/wifi_bench/bench.py'
python $bench --esp COM18 join
python $bench --esp COM18 --scope COM16 --log results.jsonl run --case udp local 0 5000 --case udp held 0 5000 --case udp fpga 0 5000
python $bench --esp COM18 --scope COM16 --log results.jsonl run --case udp fpga 4000 20000 --case tcp fpga 0 10000
python $bench --esp COM18 leave
```

The join window sends Wi-Fi credentials over USB for the current boot. Use a trusted test LAN. The PC starts each flow to port 49170 with a fresh token. Only a serial request can arm transmission. Each case takes transport, source, requested payload kbit/s (0 for unpaced), and duration in ms (100–60000). Restore the original input-only builds after testing.

## Interpreting results

Throughput uses the longer of ESP32 send time and PC elapsed time from the handshake request through the final received frame. Socket setup is excluded. `clean` means a full-duration run with complete, ordered, exact payloads. `paced_ok` additionally requires at least 98% of the requested rate and zero packets starting over 20 ms late at the sender. A clean run can still have long delivery gaps. `gap_ms` is the maximum interval between valid frames at the PC. `lag_ms` measures peak lateness relative to a steady playout schedule starting on the first frame. `retries` counts local socket backpressure events, not over-the-air retries. TCP retransmissions are transparent to this test.

## Bench results

[Completed runs](bench.csv) on one ESP32-D0WD-V3, a 2C53T V1.4 and a PC on Ethernet. The final session used 802.11b/g/n on channel 13, HT20 and modem sleep off. To reproduce the final session request `--power 78` at the first run after joining. The driver reported 60 quarter-dBm units (15 dBm) as its cap. Actual radiated power was not measured. Run `python tools/pad_probe/wifi_bench/test_bench.py` for the offline checks.

The `final` rows use the sketch here. Earlier rows come from the prior sleep-fixed build without the SPI-idle control or playout delay metric. Empty fields were not collected. The CSV includes completed runs only. During tuning there were also socket send failures under load, including an unpaced RAM run. Earlier trials suffered large stalls even at similar RSSI and the first wired check needed a connector reseat. Do not infer a guaranteed rate or a causal improvement from enabling SPI. The tests were sequential on a shared radio channel.

| Source | Unpaced UDP, 5.5 s | Unpaced TCP, 8.5 s |
|---|---:|---:|
| RAM, SPI off | 13.88 Mbit/s | 3.64 Mbit/s |
| RAM, SPI initialized | 23.65 Mbit/s | — |
| FPGA bursts | 23.05 Mbit/s | 6.10 Mbit/s |

The final session delivered all 226,353 frames in order with exact payloads, including 144,021 FPGA frames from 18,008 checked bursts. Timing was more restrictive than integrity.

| Source | Requested UDP | Elapsed test windows | Sender starts >20 ms late | Worst PC gap | Worst playout lag |
|---|---:|---|---:|---:|---:|
| RAM, SPI off | 5 Mbit/s | 20 s | 0 | 45.27 ms | 46.09 ms |
| RAM, SPI off | 6 Mbit/s | 20 s | 2 | 60.96 ms | 73.34 ms |
| RAM, SPI off | 10 Mbit/s | 15 s | 4,113 | 421.63 ms | 1,002.14 ms |
| RAM, SPI initialized | 16 Mbit/s | 15 s | 0 | 26.89 ms | 61.87 ms |
| FPGA | 8 Mbit/s | 30 s + 20 s | 0 | 30.11 ms | 32.15 ms |
| FPGA | 10 Mbit/s | 30 s + 30 s | 1 | 51.84 ms | 53.47 ms |
| FPGA | 12 Mbit/s | 20 s | 32 | 47.27 ms | 50.13 ms |
| FPGA | 16 Mbit/s | 15 s | 117 | 32.74 ms | 47.47 ms |

Start a buffered SDR trial at 8 Mbit/s (1 MB/s, or 500 k complex samples/s at 8 bits per I and Q). In the final session the two runs had no socket retries. Earlier trials at this same rate had timing misses, so test longer with a live sample counter, receiver jitter buffer and sender FIFO before committing to a fixed rate.

Final ESP32 application SHA-256 `bf20ab5066aae77f5c17f93f1b8dcea6862ae629e948653a264804305bd7197c`. FPGA package SHA-256 `00c48112f3c256a2873655a1ad6fdd6212847acbea565f68a7c25da5a17cbb54`.
