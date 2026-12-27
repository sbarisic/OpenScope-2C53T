# Instrument and USB streaming guest

This branch builds a single MCU application for a 2C53T with 224 KiB SRAM. Its two FPGA images live inside the application. This is a hardware validation candidate. Keep the existing guest as the default until cold boot, switching, acquisition and the handheld controls have passed on a compatible unit.

**Do not install this guest over the resident OpenScope and SDR pair.** Its base at `0x08007000` overlaps the resident dispatcher. The updater size check alone cannot establish compatibility. Use a separate guest-layout test unit or prepare a verified backup and recovery procedure for the complete installed layout first. A normal cold boot selects the instrument design. If the guest cannot boot, use the factory MENU + RESET recovery path and the matching known-good image for that layout. Power-cycle after a stock FPGA boot before trying a custom image.

## Build and check

Follow [the build guide](../building.md) and [FPGA setup](../../fpga/README.md) first. Use a Linux checkout with Arm GNU tools, liblz4, Python 3 and NumPy. Run from the repository root.

```sh
bash fpga/build.sh
make -C firmware -j8 guest-backports
python3 scripts/check_backports.py
make -C firmware BUILD_DIR=build-suite test-keys test-presenter test-meter-data test-stream test-image-request test-edge-counter test-ch1-pair
python3 scripts/test_ch1_response.py
```

The guest binary is `firmware/build-backports/firmware.bin`. For diagnostics `make -C firmware guest-backports RAW_FPGA=1` uses a separate `build-backports-raw` directory. Run the older `guest-coldtrace`, `guest-coldtrace-meter` and `guest-ownfpga-coldtrace` targets individually without parallel make because their clean and build prerequisites can race.

## Handheld controls

The four-mode MENU cycle and existing settings indices are unchanged. Turn GEN off, finish edits and leave any updates or modal screens before selecting **Settings → USB Streaming**. The acquisition task parks the converters at a transaction boundary, then resets. The loader consumes a complementary SRAM request once on a software reset. It checks the signature twice and reads a ramp from two instrument halves or eight streaming banks. A failed check leaves capture parked. Press OK to request a return.

The streaming screen waits for a PC request. Stopping a recording stays in that mode. OK ends the session and restarts into Settings. Neither switch rewrites the application, stores a boot preference or installs an FPGA image in nonvolatile memory. USB may disappear temporarily.

The keypad scans at a nominal 1 kHz and debounces ten stable scans per key. Ambiguous matrix rectangles suppress phantom presses. Arrow repeats start at 300 ms, or 400 ms for vertical range. Pan, trigger, navigation, timebase and range repeat every 20, 50, 80, 100 and 200 ms respectively. Meter horizontal actions are single presses.

The display uses scanline pacing with a 60 Hz timer when readback is unavailable. Acquisition has priority. The shell command `usbstat` reports scan and paint counters, DMA faults, dropped keys, raw scan count and the CH1 edge counter. Check changes between observations. A timer-paced frame does not establish synchronization with the panel. Screen dumps temporarily pause presentation at a paint boundary while capture continues. A takeover or timeout can interrupt a dump. Discard incomplete responses.

## PC capture

Install the Python host package and a .NET 10 SDK for its command-line decoder. The decoder builds on the first capture. The collector writes wire frames to disk before expanding them. Use a new basename per session. With one connected unit, the port is optional. For multiple devices, specify the current port before the subcommand. The switch command tracks the serial number across re-enumeration.

```sh
python3 -m pip install -e tools/openscope_host
openscope stream info
openscope stream enter
openscope stream capture --source 1 --divisor 50 --seconds 5 --output ramp
python3 scripts/check_ch1_recording.py ramp.jsonl --continuous
openscope stream capture --source 0 --range 0 --ac --divisor 25 --seconds 5 --output ch1
openscope stream exit
```

V2 advertises integer divisors 50 down to 2 of 12,500,000 Hz. `--rate` accepts exact integer rates. Use `--divisor` to preserve the exact fraction otherwise. `--v1` uses divisor 50. The 6.25 MS/s setting requires sufficiently compressible data and a capable host. No physical lossless throughput claim has been established on this build. Entropy, USB scheduling and storage matter.

| Source | Input |
|---|---|
| 0 | Real CH1 |
| 1 | FPGA ramp |
| 2, 3 | MCU-generated ramp at nominal rate or 20% overload |
| 4, 5, 6 | FPGA runs, triangle and ramp for codec stress |

Each capture retains `.wire`, expanded unsigned `.u8` samples and a `.jsonl` index. The index records session metadata and each block's first sample, offset, gap, count and CRC. The final counters list the device sample position, FPGA loss, MCU queue loss and faults. The host tracks parser errors and peak serial backlog separately. Unknown tails remain unknown. The verifier checks offsets, block integrity and synthetic patterns. With `--continuous` it also requires a clean STOP, matching final counters and no gaps. A partial wire file is useful for diagnosis.

For a short sweep, enter Streaming first, then run `python3 scripts/bench_ch1.py run1 --port COM16 --source 1 --seconds 5 --divisors 50 25 12 6 2` with the appropriate port. Omitting the divisor list runs all 49 rates. Each trial retains its files and a row in `trials.jsonl`. Repeat into separate directories for MCU, FPGA and ADC workloads. A pass at one rate and input covers only that trial.

## Paired ADC experiment

The regular display and FFT stay at their verified rates. `scripts/ch1_response.py` has **no write path for calibration**. Two 1,024-byte lanes at 125 MS/s cover about 8.19 µs, a fraction of even a 25 kHz GEN cycle. Use independent rising and falling edge captures. A flat trace or repeated copies of one phase cannot determine delay.

On a compatible test unit connect only GEN to CH1 and its ground. Select a 1–25 kHz square wave with GEN off. Set CH1 on, CH2 off, Normal acquisition, RUN, CH1 trigger and timebase code 00–04. Center the edge and choose a range with both plateaus visible and unclipped. The explicit capture command temporarily enables that preset. A local key, USB loss, missing polls or a five-second timeout stops it. Check GEN is off before changing connections.

```sh
python3 scripts/ch1_response.py --gen-loopback --port COM16 rising.jsonl
# Change trigger polarity on the handheld before collecting the second file.
python3 scripts/ch1_response.py --gen-loopback --port COM16 falling.jsonl
python3 scripts/ch1_response.py rising.jsonl falling.jsonl
```

The estimator separates training and validation edges, compares three crossing levels and requires phase diversity. A −30 dBc image budget at 50 MHz allows about 201 ps of timing error in the ideal two-lane model. The fixed-point research kernel tests gain, bias and fractional delay correction without using invalid endpoints. Synthetic timing and filter tests alone cannot qualify physical bandwidth. Automatic 250 MS/s selection and persistent calibration remain disabled pending per-device evidence.

## Offline results

Baseline `0850244`, source `0816954`, Arm GCC 13.2.1, same installed dependencies. Binary sizes include padding. BSS includes the statically allocated RTOS heap. Remaining address space does not measure free heap or task stack margins.

| Guest | Baseline bytes | Candidate bytes | Candidate BSS |
|---|---:|---:|---:|
| Coldtrace | 685,796 | 491,224 | 203,424 |
| Coldtrace meter | 686,924 | 492,352 | 203,424 |
| Own FPGA coldtrace | 687,628 | 493,068 | 207,520 |
| Combined, raw | — | 633,164 | 210,552 |
| Combined, LZ4 | — | 501,328 | 214,648 |

The packed guest leaves 256,432 bytes in the CDC window, 36,744 bytes in the fast code region and 13,216 bytes after linker RAM reservations. LZ4 decodes one 4,096-byte page at a time. Both 115,638-byte payloads matched the routed wire data. A separate bounded DEFLATE storage comparison produced 75,223 bytes total before decoder code. The running build uses LZ4 for its bounded page memory and diagnostic replay.

| Routed design | LZ4 bytes | LUT4 | DFF | RAM blocks | Fast / SPI / slow timing in MHz |
|---|---:|---:|---:|---:|---:|
| Instrument | 51,488 | 1,736 | 1,023 | 4/4 | 189 / 84 / 71 |
| Streaming | 47,503 | 1,720 | 780 | 4/4 | 281 / 70 / 58 |

These are routed timing estimates against 150 / 66 / 28 MHz acceptance gates. They are separate from physical sample rates. Simulations exercised trigger, capture, hold, edge counting, streaming banks, predictors and integer divisors. Host checks covered 105 two-key pairs, LCD shadow comparisons, reset flag combinations, malformed images, USB framing and file replay. Physical scan timing, visible tearing, high-rate drops, analog performance and repeated transitions still require a bench test.
