# FPGA clock master to ESP32 parallel RX

This bench image replaces the scope frequency counter with a timed pattern transmitter. It uses the classic ESP32 I2S0 camera peripheral and DMA. The ESP32 supplies no clock and all four GPIOs stay inputs with pulls disabled. The FPGA drives the lines only during a test. No chip select or external sync is needed.

| Socket | Pad | ESP32 | Signal |
|---|---|---|---|
| 1 | TDO | GPIO23 | Data 0 |
| 2 | TDI | GPIO19 | Data 1 |
| 3 | TCK | GPIO18 | PCLK |
| 4 | TMS | GPIO26 | Data 2 |
| 5 | Separate digital ground | GND | Short ground return |

Use the verified wiring on this unit only. Socket 5 is separate from the unused fifth gold pad. Keep power rails separate, the boards powered during testing and probes disconnected. Never connect competing outputs. Park the link before changing apps or resetting either board.

## Results on 2C53T V1.4 and ESP32-D0WD-V3

The [bench data](bench.csv) cover the default scan, the two-sample FIFO scan and the extended burst test. All rates use a nominal 125 MHz FPGA clock divided by an integer between 2 and 16. The host checks the received rate against that divider within 2%.

| DMA packing | Highest passing clock | First failed clock | Result at higher tested clocks |
|---|---:|---:|---|
| FIFO 1, two symbols per word | 10.417 MHz | 11.364 MHz | Mismatches |
| FIFO 3, one symbol per word | 15.625 MHz | 17.857 MHz | Mismatches through 62.5 MHz |

At 15.625 MHz, FIFO 3 checked 419,840,000 three-bit symbols in 41 separate bursts of 20,000 blocks. No mismatches or DMA faults occurred in 26.870555 s of timed acquisition. This gives **46.874 Mbit/s**, equivalent to **5.859 MB/s** if tightly packed. The actual DMA writes are about 62.5 MB/s because each three-bit symbol occupies four bytes. The [ESP32-clocked dual-SPI test](../rate/README.md) checked 79.50 Mbit/s on this harness.

The 17.857 MHz test failed with both clock polarities and all 32 tested delay settings in FIFO 3. These observations bound this implementation on one bench. They do not isolate wiring, transmitter timing or peripheral limits. The benchmark excludes USB setup, framing, packing, networking and real ADC processing. Each timed burst lasts about 655 ms at the winning setting. A loss of exactly a full pattern period could escape the pattern check.

## Reproduce

From the repository root with the usual FPGA tools, run `bash tools/pad_probe/build.sh /tmp i2s` under Linux. Check simulation, timing, pin verification and the package. The seed 1 instrument package used here has SHA-256 `f4cf05d94efd0b978bdd789f47cc7a5ee10a709b55b6fb99ca0180067ac3aff2`. Build the receiver with Arduino-ESP32 3.3.5 using `arduino-cli compile -b esp32:esp32:d1_mini32 tools/pad_probe/i2s`. Install the receiver first, verify `status` returns `CAM1 idle faults=0` at 115200 baud, then install only the [RS3 instrument FPGA](../../../docs/design/rs3.md). Select Oscilloscope with GEN off.

```sh
python tools/pad_probe/i2s/sweep.py --scope COM16 --esp COM18 --log scan3.log
python tools/pad_probe/i2s/sweep.py --scope COM16 --esp COM18 --log long3.log --case 8 20000 0 3 1 0 0 --repeat 41
```

The default sweep returns a nonzero exit code if any frequency fails. Each `--case` specifies divider, block count, clock inversion, FIFO, sync, delay and format. Sync 1 holds VSYNC, HREF and H_ENABLE high. Delay bits 0, 2:1 and 4:3 control RX_DSYNC_SW, RX_WS_IN_DELAY and RX_SD_IN_DELAY. Format 0 uses the standard word order. Each DMA block is 2,048 bytes. Use 512 symbols per block with FIFO 3 or 1,024 with FIFO 1. Keep each run under 800 ms. The host sends D0 to stop in a finally block and checks B9 F0 for idle. A hardware timeout also releases the pins after roughly 1.3 seconds.

The FPGA changes three taps of a 4,096-symbol sequence on falling edges. The receiver discards one DMA block, determines phase from the next 12 symbols and checks every word from that point without resynchronizing. The CSV counts complete matched blocks. A zero count can indicate a mismatch within the first block. Reason codes are 0 for completion, 1 for DMA fault, 2 for timeout, 3 for wrong descriptor length and 4 for a mismatch. The mismatch index is a 32-bit word offset in the failing block. The series named scan used FIFO 1 before the single-sample checker was added.
