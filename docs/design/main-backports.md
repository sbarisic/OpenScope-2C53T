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

See the [button guide](../button_manual.md) for Vertical scale, DC Levels, Sound and Light and Probe Compensation. The existing settings log stores the readout, scale, volume and effect mask. A marker in former padding distinguishes the 56-byte v3 extension from older records. Loading old settings alone does not write a migration record. The input task checks pending changes after two quiet seconds. Power loss during that interval can lose a change. The startup page and factory tables do not store these preferences.

## USB debugging and updates

An instrument session can **stop a live capture**. The host selects a single USB serial, asks a cooperating collector under the same user account to finish via a session token under `~/.openscope`, and checks the binary mode before sending shell commands. WAIT, ERROR and IMAGE_ERROR accept a binary return request. After reset the host follows the serial across port changes. A busy port, an uncooperative owner, a pending transition or failure to return ends the attempt. Recording remains stopped. Use `openscope stream info` for a non-switching status check.

The optional **Firmware Update** page shows readiness, received bytes, verification, installation and failure codes. It does not enable writes. The guarded updater requires an already provisioned, tagged dual-image guest, the exact running binary archived outside the build directory, and an FWC1 cache matching that binary byte for byte. It cannot provision the first recovery copy. A resident pair, missing recovery copy or mismatched binary requires a separate deployment procedure. The tag and CRC detect layout and transfer mistakes. They do not authenticate the author of an image.

These commands apply only to a compatible test unit. The staging command **writes the other cache slot**. Choose one operation.

```sh
# Inspect first. The last field is the verified slot mask (1 A, 2 B, 3 both).
openscope shell fwlayout
# Verify a prebuilt candidate in external storage only.
python3 scripts/cdc_flash.py firmware/build-backports/firmware.bin --running archived.bin --stage-only
# Alternatively, rebuild, verify, install and check the returning device.
python3 scripts/cdc_flash.py --running archived.bin --build-guest --install
```

The installer checks vectors, layout, build stamp and RAM-only installer code. It compares the running size and CRC, chooses a slot that preserves the recovery copy, and requires a staged manifest and device verdict before applying. After a stage-only check, use the direct CDC shell command `fwcancel` to release the update state. Cancellation leaves the staged bytes on flash. The general remote-control allowlist excludes cancellation and installation. Guest `fwswap` is disabled. A lost apply reply is ambiguous. Check the returned serial, build and layout before any further action. Never retry a write blindly.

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

## First pass offline results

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

## Second pass offline results

Compared with `1438436` on this branch, using `555a7d7` as the donor. Both FPGA designs were rebuilt with Yosys 0.66+89 and nextpnr-himbaechel 0.10-77-g32324500 and reused for both MCU trials. The design and wire bytes stayed the same. Arm GCC 13.2.1 produced these sizes in bytes.

| Guest | Before | After | Change | CDC spare | Fast flash spare | RAM spare |
|---|---:|---:|---:|---:|---:|---:|
| Packed | 501,328 | 469,172 | −32,156 | 288,588 | 30,532 | 7,952 |
| Raw | 633,164 | 601,004 | −32,160 | 156,756 | 30,484 | 12,048 |
| Coldtrace | 491,224 | 511,012 | +19,788 | | | |
| Coldtrace meter | 492,352 | 512,140 | +19,788 | | | |
| Own FPGA coldtrace | 493,068 | 512,856 | +19,788 | | | |

Shared changes including coverage fonts increase the legacy builds. The packed candidate trades 5,264 bytes of static RAM margin and 6,212 bytes of fast flash margin for the new features. BSS is 219,888 bytes packed and 215,792 raw. RAM spare accounts for linker reservations including 512 bytes of heap, 1,024 bytes of stack and the top 32 bytes reserved for DFU. The RTOS heap is already in BSS. Live task watermarks need hardware.

| Step | Packed bytes | Change |
|---|---:|---:|
| 1. Baseline checks | 501,328 | +0 |
| 2. USB session handoff | 501,328 | +0 |
| 3. Guarded installation | 503,092 | +1,764 |
| 4. Boot assets | 479,112 | -23,980 |
| 5. Compact FFT | 443,684 | -35,428 |
| 6. Coverage fonts | 456,512 | +12,828 |
| 7. Settings | 456,644 | +132 |
| 8. Measurement scheduler | 457,796 | +1,152 |
| 9. Factory zero | 458,628 | +832 |
| 10. Trigger and DC Levels | 460,324 | +1,696 |
| 11. Vertical positioning | 460,640 | +316 |
| 12. Meter series | 461,904 | +1,264 |
| 13. Partial repaint | 463,680 | +1,776 |
| 14. Sound | 464,912 | +1,232 |
| 15. Probe compensation | 469,172 | +4,260 |
| 16. Final checks and fixes | 469,172 | +0 |

The 34,185-byte splash RLE compressed to 9,042 bytes using DEFLATE, compared with 11,647 using LZ4 HC. Boot decoding borrows shared memory temporarily. FFT reconstruction uses a quarter sine table and reuses output storage. Coverage fonts trim empty columns and compress large digits. The table above includes decoder costs.

To reproduce, install the host dependencies including MCP, the .NET SDK, the native simulator dependencies and Python Unicorn. Keep the baseline ELF and its matching BIN together outside the build tree. Run from the repository root.

```sh
REFERENCE_ELF=/path/to/reference/firmware.elf bash scripts/qualify_guest.sh firmware/build-qualification
```

Set `REUSE_FPGA=1` only after a successful FPGA build with unchanged inputs. Without `REFERENCE_ELF` the linked numerical comparisons are skipped. The script keeps maps and per-target logs. Capture stdout for the tool versions, hashes, sizes and comparison summaries. Build timestamps change MCU hashes.

- The baseline had 50 firmware test targets. All 62 candidate targets passed, along with 25 installer tests, three paired-lane analysis tests and 123 Python host tests. The baseline host suite skipped six optional tests. The candidate ran them with MCP installed.
- Both RAM installer walks passed. The two compressed FPGA payloads reproduced all 115,638 wire bytes each. The native simulator passed 23 screens. Browser rendering and translation comparisons were not run.
- 145 linked ARM FFT comparisons matched, including averaging, hold and peak metadata. Across 22 measurement fixtures the interrupted rise on deterministic noise changed from about 23.84 samples to 0.915315. An independent crossing calculation matched the new result.
- 810 incremental Graph and Stats updates matched full redraws. The strip test covered 1,296,000 cells. Firmware tests also cover input, continuity priority, settings migration, invalid calibration, guard failures and probe cleanup.

### Hardware validation

See the [dual 10× GEN loopback report](../validation/main-backports-gen/README.md) for the measured results, fixes, screenshots and remaining checks. The checklist below covers the full qualification scope.

No physical performance results are inferred from these tests. On a compatible, approved unit, compare each workload with the baseline separately in runs under one minute. Record `usbstat` deltas, task watermarks, faults and capture counts before and after each run. Keep settings, inputs and host load fixed.

| Workload | Check |
|---|---|
| Idle | Cold boot, settings retention, scan cadence, repeat keys and update status |
| CH1 | Shorted zero, known low DC, trigger threshold, both probe factors, RUN and STOP |
| CH1 + CH2 | Range changes, split traces, masks, cursors and channel alignment |
| FFT | Full bins, stable peaks, averaging, drawing load and fresh capture rate |
| Meter | Step and settling latency, Graph and Stats agreement, audible previews and continuity priority |
| Streaming | Both transitions, capture stop and automatic return, sustained rate, gaps and tail counters by input |
| Probe tool | Each 10× probe, loss of trace, timeout, GEN off and restoration |
| Update | Recovery copy, tagged install, same-device readback and unrelated storage integrity |

The scheduler targets level updates every 60 ms and timing every 180 ms per channel with one outstanding 1,024-byte copy. It can run synchronously if the worker lacks heap. Check timing age, rejected jobs and CPU cost on the bench. Only the supported slow bank uses factory endpoint midpoints. Fast and paired-lane references and per-unit gain changes remain disabled.
