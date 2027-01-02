# Three-lane FPGA to ESP32 DMA benchmark

On this 2C53T V1.4 and ESP32-D0WD-V3, the ESP32 supplies an 80 MHz SPI3 clock. The FPGA supplies three data bits per cycle. The GPIO matrix routes constant zero to the fourth QIO input. No external chip select or extra wire is needed.

| Exterior socket | FPGA | ESP32 | Direction during test |
|---|---|---|---|
| 1 | TDO | GPIO23, D0 | FPGA to ESP |
| 2 | TDI | GPIO19, D1 | FPGA to ESP |
| 3 | TCK | GPIO18, clock | ESP to FPGA |
| 4 | TMS | GPIO26, D2 | FPGA to ESP |
| 5 | Separate digital ground | GND | Short return wire |

Use the verified mapping only. Socket 5 is separate from the unused fifth gold pad. Keep supplies separate and both boards powered during testing. Use no other loads or probes. The ESP32 must keep all three data pins input-only, including GPIO26. **Do not run the old dual-SPI master with this FPGA image** because it drives GPIO26. Park both devices before changing firmware or wiring. This test replaces the frequency counter. Restore the input-only FPGA before returning to other ESP32 firmware.

## Operation

Three PRBS23 generators with different seeds advance on falling edges. The 125 MHz FPGA clock samples the incoming clock to detect inactivity. After about 1 µs of quiet it pulses reset, releases the three outputs and reseeds all three lanes. The ESP32 inserts at least 3 µs between DMA transactions. This protocol requires uninterrupted clocking inside each block. A pause can reframe the data.

Each 16,384-byte DMA buffer holds 32,768 QIO symbols, with the earlier symbol in the high nibble. A training transfer sets the integer offset on each lane once per run. At 80 MHz all three measured offsets were three clocks. The checker excludes four leading DMA bytes per block. It checks the remaining 32,760 symbols against the expected pattern without retraining between blocks. The corresponding packed length is 12,285 bytes. For a payload design, reserve a known prefix and clock out the pipeline tail.

- Work 0 compares the unpacked DMA buffer directly, including the zero lane. Throughput counts only the three useful bits per symbol.
- Work 1 compacts the symbols with shifts and masks. The first chronological symbol occupies bits 2:0 of the packed byte stream.
- Work 2 uses a 64 KiB table mapping two DMA bytes to 12 bits. Both packing paths compare their output against a separately generated scalar reference.

## Reproduce

From the repository root with the usual FPGA tools, run `bash tools/pad_probe/build.sh /tmp triple` on Linux. Check the simulation, timing, pin direction and package results. To test both packers on a host with GCC, run `g++ -O3 -x c++ tools/pad_probe/triple/pack_test.cpp.in -o /tmp/pack-test && /tmp/pack-test`.

Build the receiver with Arduino-ESP32 3.3.5 using `arduino-cli compile -b esp32:esp32:d1_mini32 tools/pad_probe/triple`. Install the ESP32 first. Check that `status` at 115200 baud returns `TRI1 idle faults=0`. Install only the [RS3 instrument FPGA](../../../docs/design/rs3.md), select Oscilloscope with GEN off and verify the BA A5 idle signature.

```sh
python tools/pad_probe/triple/sweep.py --scope COM16 --esp COM18 --log bench.log --case 80 3600 3 2 0 3 --case 80 3600 3 2 2 3 --repeat 25
```

The six fields are requested MHz, blocks, SPI mode, clock drive, work and extra gap in microseconds. The ESP32 cuts a run short after two bad blocks or approximately 1.8 s. The host checks both idle states between runs. With no explicit cases, it also exercises the lower clocks that failed here.

## Measurements

See [bench.csv](bench.csv). The rates and tune series used the initial input-only routing with the two original comparison paths. The lut, compare and long series include the lookup table optimization. The extended results below combine the compare and long series at mode 3, clock drive 2 and a 3 µs extra gap. Time includes SPI setup between DMA blocks and final validation. It excludes training and serial commands between runs.

| 80 MHz path | Runs × blocks | Useful bytes checked | Timed seconds | MB/s | Mismatches |
|---|---:|---:|---:|---:|---:|
| Raw comparison | 25 × 3,600 | 1,105,650,000 | 37.969398 | 29.120 | 0 |
| Shift and mask packing | 3 × 3,000 | 110,565,000 | 4.217226 | 26.217 | 0 |
| Lookup packing | 25 × 3,600 | 1,105,650,000 | 39.071200 | 28.298 | 0 |

The packed and checked rate is 43.2% higher than [dual SPI on the same wiring](../rate/README.md). Short 80 MHz runs also passed in modes 0 and 3 with all four clock drive levels. At 5, 10, 16, 20, 26.667 and 40 MHz the initial tests showed pattern errors, including with both clock polarities. The cause remains unresolved. Do not rely on an automatic downgrade to these rates.

These are one-way repeated PRBS bursts on one harness. They exclude ADC acquisition, USB and Wi-Fi forwarding. The GPIO matrix path exceeds [Espressif's documented 40 MHz limit](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/spi_master.html#gpio-matrix-and-io-mux). The 80 MHz clock comes from the SPI driver and was cross-checked against the transfer times. There was no independent clock measurement.

Tested FPGA seed 1 package SHA-256 `00c48112f3c256a2873655a1ad6fdd6212847acbea565f68a7c25da5a17cbb54`. ESP32 final application SHA-256 `1744bd841c0e9638b699b6edd1341c5d413e4f0a06f66776ad9d984b0204ba7f`.
