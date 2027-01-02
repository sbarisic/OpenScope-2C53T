# ESP32 receive benchmark on the four FPGA pads

Bench-only alternative to the static pad test. The scope transmits two PRBS23 streams with distinct seeds. It gives up the scope frequency counter to fit this test. Use the normal instrument image for measurements.

The ESP32 supplies clock and select. The FPGA supplies data. Do not select any other app, change wiring or reset the scope during a burst. Use a short common digital ground, separate supplies, no probes and the verified pin assignment below. Only run with both boards powered. Park the receiver before changing the scope configuration.

| Exterior socket on this unit | FPGA pad | ESP32 | Role |
|---|---|---|---|
| 1 | TDO | GPIO23 | IO0 data into ESP32, input only |
| 2 | TDI | GPIO19 | IO1 data into ESP32, also single-lane input |
| 3 | TCK | GPIO18 | Clock from ESP32 |
| 4 | TMS | GPIO26 | Active-low select from ESP32 |
| 5 | Separate digital ground | GND | Return path |

The fifth gold pad remains unused. Both FPGA outputs are high impedance when deselected. The FPGA requires at least three 25 MHz clock edges deselected to reset the PRBS. The receiver only starts a burst by serial request. It returns to inputs after each run and keeps a weak pull-up on select.

## Reproduce

From the repository root with the usual FPGA toolchain, run `bash tools/pad_probe/build.sh /tmp rate` under Linux. The rate build uses seed 1. Check for passing simulation, timing, I/O direction and RS3 image checks. Build the receiver with Arduino-ESP32 3.3.5 using `arduino-cli compile -b esp32:esp32:d1_mini32 tools/pad_probe/rate`. Install the idle receiver first and only replace the instrument FPGA role per the [RS3 instructions](../../../docs/design/rs3.md). Select Oscilloscope with GEN off. The host checks for the B8 diagnostic and idle state before starting.

```sh
python tools/pad_probe/rate/sweep.py --scope COM16 --esp COM18 --log bench.log --case 40 2 960 3 1 128 2
```

Arguments after `--case` give requested MHz, lane count, block count, SPI mode, GPIO matrix selection, clock duty in 256ths and ESP clock drive setting. Repeat the flag for more cases. A run stops early after two bad blocks or approximately 1.8 s. The clock field comes from the ESP32 SPI driver. Each run uses one untimed training block to estimate per-lane integer delay. During timing, DMA alternates two 16 KiB buffers while the CPU compares the preceding block. Four prefix bytes per block are excluded. The time includes select gaps and final comparison. Only use complete, error-free runs for rate estimates. A single slipped clock can cause many mismatched bits.

## Original wiring on 2C53T V1.4 and ESP32-D0WD-V3

With just a USB ground path, even 1 MHz failed on the original test image. Adding a dedicated ground made 20 MHz dual reliable over 40,950,000 checked bytes. The revised FPGA uses drive 4, slow slew and a filtered PRBS reset. The final bitstream package SHA-256 is `7abf4f563f000c805b74de3519a7fe428fc8a548b39f0e44bc7b7e3431d61a80`.

| SPI clock | Data lanes | Checked throughput | Result |
|---|---|---|---|
| 20 MHz | 2 | 4.983 MB/s | Pass |
| 26.667 MHz | 2 | — | Errors |
| 40 MHz | 1 | 4.984 MB/s | Pass |
| 40 MHz | 2 | 9.937 MB/s | Pass |
| 80 MHz | 1 or 2 | — | Errors |

The fastest setting used mode 3, GPIO matrix on both lanes, 50% duty and clock drive 2. Ten separate runs of 960 blocks had zero measured lane shift and zero mismatches across 157,248,000 checked bytes in 15.823782 seconds of total timed transfer. This tests a repeated pattern in bursts, one way, on one wiring setup. It excludes training, serial commands, USB, Wi-Fi, capture and application processing. The nonmonotonic results make clock selection important.

## Retest with cleaned-up wiring

The first weak-pull check found TCK stuck high on the FPGA side while GPIO18 read low on the ESP32. Reseating the clock connection and checking the ground return restored the mapping. The same FPGA package and ESP32 receiver then passed the [dual-SPI retest](rewired.csv). The short sweep also passed at 26.667 MHz, which failed on the earlier wiring.

| Clock | Bursts × blocks | Checked bytes | MB/s | Lane delay in clocks | Bit mismatches |
|---|---:|---:|---:|---|---:|
| 40 MHz | 10 × 960 | 157,248,000 | 9.937 | 0, 0 | 0 |
| 80 MHz | 5 × 1,920 | 157,248,000 | 19.759 | 3, 3 | 0 |

Both rows use mode 3, GPIO matrix on both lanes, 50% duty and ESP clock drive 2. At 80 MHz the first three received clock positions precede the aligned pattern. Allow for this delay in a real protocol, including trailing clocks to collect the final bits. With the mixed direct and GPIO matrix routes the short 80 MHz tests reported unequal lane delays of 2 and 4 clocks.

```sh
python tools/pad_probe/rate/sweep.py --scope COM16 --esp COM18 --log bench.log --case 80 2 1920 3 1 128 2
```

The additional 30 endurance bursts at 80 MHz brought the total to 1,100,736,000 checked bytes in 55.708123 seconds of timed acquisition, or 158.072 Mbit/s. All 35 bursts reported the same three-clock training offset on both lanes, with zero bit mismatches. Each burst was approximately 1.59 seconds. This is a one-way repeated test pattern with separate chip-select intervals and four excluded prefix bytes per block. It measures the link on this harness, without buffering ADC data or forwarding it over Wi-Fi.
