# OpenScope flash and RAM audit

## Resident OpenScope with dedicated CAN

The measured OpenScope image occupies **455,100 of 524,288 bytes**, leaving 69,188 bytes in the application slot. The preceding 513,704-byte build left 10,584 bytes. The net saving of 58,604 bytes includes the cost of the new CAN FPGA configuration, its boot reader and the decoder and screenshot changes. The separate instrument, streaming, Radio and SDR components stayed in place.

| Resource | Original | Resident storage | Verification |
|---|---:|---:|---|
| CAN FPGA wire bytes | 115,638 | 11,250 | Two independent raw DEFLATE streams, byte comparison against routed image and FPGA startup test |
| Boot splash RLE | 34,185 | 9,042 | DEFLATE round trip, same RGB565 pixels |
| 4096-point real and 2048-point complex twiddles | 32,768 | 4,100 | Reconstructed in turn from a quarter sine wave. All 8,192 coefficients including signed zero and 64 full transforms match CMSIS bit for bit. |
| 2048-point bit reversal | 7,616 | 0 table bytes | Rotate the mixed-radix permutation directly after each CFFT with a 256-byte visited set in magnitude scratch |
| Utah teapot | 11,502 | 4,126 | Symmetric vertices and common edge offsets, 471 original projections and raster masks compared |
| Small, medium and large font coverage | 20,904 | 14,806 | Trimmed blank rows. All 285 glyphs match the source, including antialiasing and partial updates. |

These are data sizes. They exclude code and alignment. The mesh remains editable in `teapot_mesh.inc`. The Makefile packs it locally. Neither geometry nor FFT savings depend on reducing the display resolution or sample count. The compact FFT assumes the scalar forward CMSIS implementation. The input, output and magnitude buffers must be distinct. The real split stage reads each coefficient pair before overwriting it with the result. Recheck that ordering if updating CMSIS or changing the scalar implementation. The Cortex-M4 assembly loads two complete swaps before writing either one. Sequential overlapping swaps can pass a scalar host test while corrupting real spectra. This build bypasses the assembly for this transform and rotates each permutation cycle directly.

For the linked Cortex-M4 check, build a standard guest-stream reference with the ordinary CMSIS tables, then the resident candidate. Install Python Unicorn in the build environment. The two comparisons cover 145 FFT cases and 22 measurement cases. The FFT test compares the 2,048 live bins, averages, peak hold and metadata, including full-scale alternation, impulses, random data, silence and partial captures.

```sh
make -C firmware guest-stream BUILD_DIR=build-reference DISPLAY_PIPELINE=1 CAN_LISTEN=1
make -C firmware guest-instrument RESIDENT=1 DISPLAY_PIPELINE=1 CAN_LISTEN=1
python3 scripts/compare_display_fft.py firmware/build-reference/firmware.elf firmware/build-resident/firmware.elf
python3 scripts/compare_measurements.py firmware/build-reference/firmware.elf firmware/build-resident/firmware.elf
```

The default 99,840-byte shared pool also supplies boot scratch before acquisition begins. The link margin below the handoff is 4,520 bytes after reservations. This is separate from task stack watermarks.

The build processes the original three text fonts with [trim_font.py](../../scripts/trim_font.py). Each glyph stores two bytes for its top margin and number of rows with ink. Widths, advances and row stride stay unchanged, so the FFT can still read a single column directly. Large numeric fonts retain their existing run encoding. `test-font-trim` links the unmodified bitmaps under separate names for a pixel comparison.

Run `make -C firmware test-keys test-fft-compact test-font-trim test-can-listen`, the [CAN asset checks](can_monitor.md#reproduce-the-offline-checks) and `python3 scripts/audit_firmware_memory.py firmware/build-resident/firmware.elf --expect resident`. The audit checks linked compressed bytes against their original data and reports sizes per member.

Short hardware checks used timer pacing, both channels at 1.27 V/div, 5 MS/s and a 500 kbit/s alternating CAN pattern. Over three seconds per view, FFT, Split and Waterfall measured 42.44, 43.91 and 47.48 FPS respectively. No display DMA faults were recorded. The live FFT showed the expected component near 250 kHz. Frame rate varies with the trace and pacing.

## Earlier streaming guest

The earlier image was the uncompressed `guest-stream CAN_LISTEN=1 DISPLAY_PIPELINE=1` build. Hardware testing used the 2C53T with disconnected inputs. No FPGA logic, factory tables, display precision, sample depth, app slot boundaries or update protocol changed.

## Matched build

Based on `df5dd35e11c12d970feeb3705b1b8f292bbf9221`, GNU Arm GCC 13.2.1, GNU ld 2.42, Cortex-M4 hard float. The input `scope.fs` SHA-256 was `9ce0e761f7706816620a2e0c3a19418214bf737fa4c7032d4ac113d6afe23e8b`. The wire bytes hash to `49e922e399cf700474b04426b514e487f29adf8d8a78fe89fba83e17cf946644`. Build timestamps change the binary checksum. The original deployed CRC32 was `18650B43`, the matched reference was `1318B83E`.

| Cumulative step | Binary bytes | Step delta | Free in 757,760 B slot | BSS bytes |
|---|---:|---:|---:|---:|
| Reference | 755,464 | | 2,296 | 224,612 |
| One FPGA owner | 639,904 | -115,560 | 117,856 | 224,612 |
| Select CMSIS tables | 559,904 | -80,000 | 197,856 | 224,612 |
| Share fuse data and ASCII map | 558,844 | -1,060 | 198,916 | 224,612 |
| Reduce scratch and check pool claims | 558,916 | +72 | 198,844 | 223,588 |

- Both old copies started at file offsets `0x579c6` and `0x74f88`. The new single owner in `drivers/fpga_payload.c` feeds both boot transports and USB replay. Label-only references can be collected separately. Relative to removing precisely 115,638 bytes, the first build retains 14 bytes of extra read-only data including alignment, 8 bytes of extra hot code and 56 bytes of additional alignment before text. The final copy starts at `0x5750c`.
- The generic CMSIS switch retained tables for every length. Only the 4096-real twiddles, 2048-complex twiddles and 2048 bit reversal are needed. Restricting the existing library saved 79,512 bytes of constants and 488 bytes of code. The radix-2 fallback stays separate.
- The fuse model and two screens now share all five rating tables, their index and the names. Three fonts share the identical 95-entry printable ASCII map. All six regenerated font files matched. Distinct coverage, packing and sparse maps remain intact.
- Remaining identical objects include a 20-byte FFT abbreviation list and two 16-byte vendor clock tables. The tiny lists have separate UI and vendor owners. The duplicated inline color blending and slot validation routines have timing or update isolation constraints. No blanket merging, changes to vendor code, or removal of diagnostics. The splash and distinct glyph data remain live.
- The final image has 388 vector bytes, 64,368 hot bytes, 180,648 text bytes, 312,004 read-only bytes, 16 bytes of ARM/init/fini entries, 1,480 initialized RAM bytes stored in flash and 12 bytes of inter-section fill. The hot boundary ends at `0x08016cf8`, below `0x08020000`.

## RAM ownership

The MCU has 229,376 bytes of RAM. The final link uses 1,480 bytes of initialized RAM, 223,588 BSS, 104 no-init and 1,540 bytes of linker reservations including alignment, a 512-byte C heap and 1,024-byte main stack allowance. The remaining 2,664 bytes include a protected 32-byte handoff above `_estack`. Usable static margin below the handoff rose from 1,608 to **2,632 bytes**. The RTOS heap is already in BSS.

| Owner | Bytes | Lifetime and reason |
|---|---:|---|
| Shared pool | 99,840 | 8-byte aligned. Cleared on owner changes. Invalid and oversized claims now fail before eviction. A released pool cannot be obtained with NONE. |
| FFT and Waterfall | 81,920 + 17,920 | Both live until FFT release. The 56 x 320 waterfall follows the 4096-point workspace. The radix-2 host layout needs 98,304 + 17,920. |
| CAN | 94,968 session in host test | Target size is checked against the pool at compile time. Exclusive across RUN and STOP. Exit stops DMA before release. Ordinary release cannot evict CAN. |
| Time history or envelope | 71,680 | The larger union member has two hit banks, fade levels and changed column flags. Separate legacy persistence uses 69,120. Compile-time checks distinguish these two. A 153,600-byte screenshot claim cannot fit. |
| LCD | 38,400 + 1,304 | Shadow and DMA transfer state, including alternating strips. Keep DMA source live until completion. |
| Scope | 4,156 + 4,096 + 8,192 | Screen snapshot, staged/published fractional samples and frequency worker arrays can overlap. Keep the 4,040-byte FPGA state and 2,048-byte USB snapshot/update scratch separate. |
| Seam rotation | 512 | Acquisition task saves the shorter side and shifts the other in place. All 1,025 split positions compared with a reference. Saves 512 bytes. |
| Stream queue | 8,768 | All 16 slots retained. The producer owns the unpublished head until submit. During overflow it drains the FPGA into that slot and counts the loss. Stalled USB tests check all 14 published data frames across wrap. Saves another 512 bytes. |
| FreeRTOS | 31,744 | Funds tasks, queues, stacks and dynamic data. Boot allocates two 1,024-byte staging buffers. The timing job has its own 1,024-byte copy. X-Y lazily retains two 1,024-byte arrays. Meter caches and optional logs have independent lifetimes. |

In this build the display, USB, FPGA, timing, input and meter polling tasks reserve 768, 768, 640, 416, 384 and 192 words respectively. The scheduler, timer, UART, buzzer and other tasks also consume heap. The lowest observed free heap was 7,024 bytes after the mode sweep. The control reported 8,264 before optional UI allocations. Display and timing retained 391 and 201 words (1,564 and 804 bytes). The meter and X-Y caches are allocated on demand. These are different workloads.

GCC stack frames include main 64, FPGA init 64, bit-bang configuration 40, byte exchange 20, USART2 ISR 64 and DMA1 channel 1 ISR 24 bytes. These are individual frames. The 20,584-byte alternator analysis frame is absent from the linked image. Beware enabling it on a small task. The hook for exhausted RTOS heap enters the fault display, so a caller's NULL check alone cannot guarantee recovery. No heap/stack reductions. The firmware does not expose a boot or nested interrupt high-water mark, largest free block or fragmentation measurement. Forced heap exhaustion, all optional logging combinations and worst-case interrupt nesting remain unmeasured.

## Validation

| Build | Bytes | FPGA selection |
|---|---:|---|
| Application / guest | 531,096 / 518,936 | stock, once each |
| Coldtrace / coldtrace-meter | 516,588 / 517,716 | stock, once each |
| Guest debugclk / ownfpga-coldtrace | 518,040 / 518,496 | debugclk / archived own, once each |
| Guest stream without CAN / legacy display with CAN | 543,516 / 540,588 | stream, once each |
| Caldump / emulator | 94,076 / 257,580 | absent |
| Hardware test / bootloader | 2,264 / 12,276 | separate images, no payload |

The owner switched stock to debugclk to stock in one incremental object directory. The stock guard matched the original V1.2.0 image at file offset `0x4ad19`. The diagnostic replay test uses synthetic MISO on the actual linked Thumb function. It verified all transmitted bytes and sampled windows, including first, last and non-FF counts. Hardware SPI framing was not probed electrically.

The ARM tests matched 25 FFT comparisons including all 2,048 bins and 22 measurement cases. Native tests covered seam and stream overflow, pool layouts, CAN pause/timeout, filters, UI, calibration, display, FFT, meter, USB and slots. ASan and UBSan exercised the changed buffer paths. All 24 native emulator screens passed. Browser translations were not tested. All 25 CDC installer unit tests passed and the RAM installer check walked six RAM functions in each of the reference, single and final images. The build suite passed locally with the actual stream input. Hosted CI was not run.

Slot A first ran the single-copy image (`FC81D70D`), then the final image (`93E13EAE`, SHA-256 `b1f6a3d027bd73c3c44fbbf2ea877e72ed1ccae69dfa917295f674018993e2bf`). Slot B remained 736,380 bytes, CRC32 `7F2E693C`. The running build reported bit-bang transport, all 115,638 bytes sent, DONE_FINAL set and fresh independent channels. A clean rebuild matched apart from the three compile-time strings.

Normal capture measured 62.7 fresh records/s versus 62.7 in the single-copy control. Peak measured 62.4. At 25.6 us/div the FPGA reported normal when asked to average. At 64 us/div it confirmed averaging with fractional samples. The original timebase and normal acquisition were restored. Short display checks measured about 60 frames/s in Time, 57 in Persistence and 29 to 32 in FFT, Split, Waterfall and X-Y. No LCD faults. Heavy views skipped display slots and the X-Y run counted one dropped timing job. These counters are distinct from USB sample loss.

Four-second FPGA pattern and CH1 checks averaged 250,163 and 250,051 samples/s respectively, with zero missing samples, bad frames, pattern errors or writer drops. Checked all meter layouts and entered continuity with open leads. The operator stopped CAN and returned to Settings. Fresh scope captures resumed and DC Voltage, Big, Meter startup were restored. No live CAN bus, continuity contact timing, long soak or absolute accuracy test was performed.

## Compression decision

Offline envelope version 1 records the algorithm, encoded/original sizes, CRC32 and label. Inputs must pass the sync and ID checks. The host runner checks deterministic output, exact reconstruction, truncation, corrupt lengths, invalid references, labels and checksum failures. Results include framing.

| Design | Raw | DEFLATE, 1 KiB window | Independent LZ4, 1 KiB blocks |
|---|---:|---:|---:|
| Stream | 115,638 | 40,017 | 59,825 |
| Debugclk | 115,638 | 9,778 | 18,091 |
| Archived own | 115,638 | 38,774 | 58,598 |
| Stock | 115,638 | 25,949 | 41,336 |

The experiment uses system zlib and liblz4 on the host. No codec is linked or redistributed in the guest. An independent offline Thumb LZ4 block probe took 194 bytes of code, 20 bytes of compiler-reported stack and 1,024 output bytes, excluding envelope, verification and transport. All 113 stream blocks matched. The slowest took 8,722 emulated instructions. These are instruction counts, not measured cycles. The synchronous 60 MHz hardware SPI path has only 32 MCU cycles per byte. A complete block decode inserted in that loop cannot maintain the existing cadence. The active GPIO boot path also needs evidence on permissible pauses. The decoded image exceeds the CMSIS pool by 15,798 bytes. Keep raw storage until the active paths demonstrate valid bus timing, bounded error recovery and paired warm and physical cold starts with at most 1,000 ms added delay.

## Reproduction

Run from the repository root with the usual vendor trees, the Arm tools and the actual synthesized stream file. Unicorn is needed for linked replay. The storage comparison uses system liblz4. The build test uses its own output directories.

```sh
KEEP_GATE_BUILDS=1 REQUIRE_STREAM=1 python3 scripts/test_firmware_build.py -v
python3 scripts/test_audit_firmware_memory.py
python3 scripts/audit_firmware_memory.py firmware/build-gate-stream/firmware.elf --expect stream
python3 scripts/compare_fpga_replay.py stream firmware/build-gate-stream/firmware.elf
python3 scripts/compare_fpga_storage.py
make -C firmware BUILD_DIR=build-memory-tests test-trig-edge test-shmem-layout test-stream test-stream-slots test-can-listen test-fuse test-font test-fft-live test-measure-refresh test-presenter test-spectrum-history test-lcd-shadow
```

The audit reconstructs the binary from load sections, checks the live map and groups exact named objects of at least 16 bytes after coalescing aliases. Cross-object subrange review uses nonuniform 64-byte seeds and reports extended matches of at least 128 bytes. It omits low-entropy seeds, unlabelled strings, padding and intra-object runs. Candidate savings are review estimates. Use actual binary deltas to budget an update.
