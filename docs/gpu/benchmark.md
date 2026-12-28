# FPGA display and rendering measurements

These are single-unit development measurements on a FNIRSI 2C53T. SPI rates are calculated from the clock tree. DWT measures elapsed core cycles between submissions and final drains, including USB service between frames. FPS counts completed transfers. The display has its own refresh clock.

## 3D racing at 60 MHz

The 122,144-byte gaming image (CRC32 `72156d12`) projects a shared 3D mesh for the four cars and adds roadside geometry. These measurements used the same firmware, 240 MHz CPU, 60 MHz SPI, native rows and maximum quality. For each preset, run the silent pilot for four seconds with USB `index 0`, then repeat with `index 2` for automatic selection. Both trials start from the same pose. The faster path completes more frames during the window.

| Racing preset | RGB565 FPS | Indexed FPS | Gain | Indexed p99 | Bytes per direction per frame |
| --- | ---: | ---: | ---: | ---: | ---: |
| Night Run, tunnel (5) | 43.34 | 64.10 | 48% | 18.85 ms | 82,940 |
| Red Mesa, grid (10) | 41.77 | 57.53 | 38% | 19.58 ms | 84,469 |
| Night Run, approach (3) | 43.15 | 62.35 | 45% | 18.48 ms | 83,359 |

Full RGB565 used 156,168 bytes per direction per frame. The indexed runs sent about 46–47% fewer bytes. Their slowest frame took 19.91 ms. None of the six runs reduced scene quality. Accelerating with sound enabled in a separate short interactive run measured 62.25 FPS. Beacon Isle continued to use compact RGB565 and measured 52.34 FPS while moving and jumping.

All 16 race presets passed FPGA pixel comparison at 60 MHz on the handheld. The separate USB screenshot command captured the gallery at its usual 30 MHz SPI setting. Offline checks included 100,000 randomized close formations, 8,880 crowded track positions, 500 randomized scanlines against an independent depth buffer, and 32 compiled firmware scenes replayed through SPI simulation. These short tests do not establish reliable operation on every unit at an above-spec clock.

## 60 MHz game profile

The enhanced scenery build (120,612 bytes, CRC32 `cb30d906`) uses the RGB565 return path. Both games launch at 240 MHz core and 60 MHz SPI. This SPI setting exceeds the rated speed. The results describe one handheld and short tests.

Run `python scripts/gpu_games.py SERIAL NEW_FOLDER --speed 60 --seconds 4` from the idle launcher. Each of the 14 silent tests retained maximum detail with zero quality changes. The table shows the default gameplay paths. P99 is the slowest scene's 99th percentile in each group.

| Scene | FPS | P99 (ms) | Worst frame (ms) |
| --- | ---: | ---: | ---: |
| Night Run, six native scenes | 45.01–45.24 | 22.42 | 22.51 |
| Red Mesa, two native scenes | 45.10–45.18 | 22.31 | 22.36 |
| Beacon Isle, repeated identical rows | 58.56 | 19.49 | 28.55 |

The unoptimized island control sent every row and averaged 44.04 FPS with a 34.44 ms worst frame. Separate short interactive checks with USB key input and sound enabled measured 44.90 FPS accelerating in Night Run and 56.45 FPS moving and jumping in Beacon Isle. Neither reported audio underruns, clipping or dropped key events. These are transfer rates, not measurements of panel refresh.

The host stress test covered 8,880 crowded positions and 30,000 randomized formations without dropped spans. The compiled guest and SPI simulation matched the reference on 32 frames (2,457,600 pixels). The clock and indexed diagnostic images remain separate builds. The indexed build uses size optimization for the race module, so compare transfer formats within that build.

## Earlier benchmarks

![Median and 99th percentile frame times from the handheld](frame-times.svg)

The [recorded cycle intervals](frame-times.csv) include the initial DMA qualification and selected game runs. Regenerate the chart with `python scripts/gpu_report.py`. The chart pools frames for a configuration, while the table below shows individual runs and the worst run's p99. The initial chart covers the first build series. The newer GPU has [separate hardware results](#full-races-and-scene-tests).

## Display qualification

The CPU, DMA2 and DMA1 all wrote the reference image to XMC address `0x60020000`. Early DMA2 code disabled the channel as soon as the counter reached zero. It failed the completion check. Waiting for the hardware completion flag before disabling the channel resolved that failure. Small transfers of 1, 17, 320, 5,120 and 38,400 pixels preceded the full direct frame. The pattern test sends two 38,400-word halves to avoid counter overflow. The alternate path overlaps one line of DMA1 reception with DMA2 draining the other line.

| SPI | Path | Frames in three 30 s trials | FPS, idle / polling / idle | Lowest CPU retention | Worst trial p99 |
| --- | --- | --- | --- | --- | --- |
| 60 MHz | Direct | 1,464 / 1,441 / 1,464 | 48.78 / 48.01 / 48.78 | 94.9% | 22.16 ms |
| 60 MHz | Two lines | 1,426 / 1,399 / 1,426 | 47.53 / 46.61 / 47.53 | 93.3% | 22.71 ms |
| 48 MHz | Direct | 1,171 / 1,145 / 1,171 | 39.03 / 38.15 / 39.03 | 94.2% | 28.03 ms |

All nine completed with zero reported transfer errors. The operator confirmed the CPU reference and the moving diagonal looked correct. No high-speed camera measurement was made. Single direct frames at 3.75, 7.5, 15 and 30 MHz measured 3.05, 6.10, 12.20 and 24.41 FPS equivalent. Eight FPGA patterns matched the CPU in SRAM across the rate sweep. Rechecking pixels adds CPU time and is excluded from throughput trials.

CPU retention compares a repeated group of eight transformed vertices with clipping, lighting and an output checksum. Throughput was 271,087 groups/s alone at 240 MHz and 257,376–261,555 with direct transfers. At 192 MHz it was 213,993 alone and 201,557–206,218 during transfers. This synthetic workload leaves room for CPU-side scene preparation. The race measurements below include real scene work.

The usual APB1 maximum of 120 MHz and divide-by-two SPI prescaler give 60 MHz. That is already above the nominal 50 MHz SPI rating. The 48 MHz profile uses a 192 MHz core and 96 MHz APB1. No higher bus overclock was attempted. The USB reference remains ACC-trimmed HICK. Tick and button scan counts matched across the profile test. The timer-based piezo reloads are recalculated on a change.

## Rasterizer

![FPGA cube test with overlapping translucent panels](cube.png)

The initial pattern source used 204 LUTs. The first corrected span engine routed at an estimated 104.29 MHz with a 66 MHz constraint, 722 of 2,304 LUTs and three of four block RAMs. This estimate describes internal timing. Wire timing and the panel are separate measurements.

| Workload | SPI | Result |
| --- | --- | --- |
| Cube, sequential host preparation | 60 MHz | 41.83 FPS |
| Cube, overlapping preparation | 60 MHz | 46.56 FPS |
| Night Run, three 30 s runs | 60 MHz | 45.25 / 44.43 / 45.30 FPS |
| Night Run, 12 s | 48 MHz | 36.15 FPS |
| Beacon Isle, 15 s before overlap | 30 / 60 MHz | 19.58 / 33.12 FPS |
| Beacon Isle, 15 s after overlap | 30 / 48 / 60 MHz | 23.44 / 36.01 / 45.03 FPS |

The cube comparison found a texture addressing fault at column 215 of row 147. Capturing the increment at span issue prevents the next state command changing the end of the current span. The corrected engine matched 58 consecutive cube frames and eight presets per game on hardware. The test driver completed the race in 83.63 simulated seconds with three overtakes, seven contacts and a 26.56 s best lap. The island pilot collected five gems in 12.99 simulated seconds. The race trials start at three different points and include a finish screen. They do not measure one uninterrupted race. Remote trials use silent playback. Physical controls, sound, long-term thermal behavior and input-to-photon latency still need separate acceptance.

## First hardware protocol

- MCU coordinates use a top-left origin, pixel-centre coverage and half-open rectangles. Near-plane clipping precedes projection. The MCU bins triangles by first covered row and walks active edges, splitting long depth gradients into shorter spans.
- SPI3 uses mode 3, 16-bit words, most significant bit first. CS high ends a transaction. The header consists of opcode, three frame bits above an eight-bit row, frame data and checksum. The first reply word is discarded, followed by ID `4751`, version/status and a row echo.
- Opcode `4701` selects test patterns. `4702` sends 320 command words for the next row while returning 320 RGB565 pixels for the preceding row. Discard the first result and submit one empty row to drain the last visible line. The header reports errors for the preceding packet. The two CPU packets have exclusive DMA and preparation ownership. FPGA execution and presentation share SCLK. There is no asynchronous crossing.
- Each four-word operation is a NOP, texture row upload (`2000`, slot 0–63, sixteen bits, reserved), texture origin and stride (`4000`, unsigned 8.8 origin, unsigned 8.8 step, reserved), or span. A span has bit 15 set with an inclusive nine-bit start. Bits 14 through 11 select half blend, suppress depth writes, texture shading and cutout. The next word carries the inclusive end and six-bit texture row. The last two words give reciprocal depth and RGB565. Depth zero clears. Equal depth replaces the old pixel. Blending truncates each channel before addition.
- The scheduler inserts NOPs for read/write latency and limits each line to 320 words. A malformed span, overlap, unfinished draw or bad XOR reports an error. The XOR is a lightweight consistency check with no protection against reordering. No queue survives a frame restart. The checker path separately compares every returned pixel with the C interpreter.
- The first version uses one-bit texture masks, per-span depth, flat colors and CPU fog. The voxel view uses a 160 × 120 height field expanded to full panel resolution. The next frame is cast while the previous field is transmitted, adding a frame of latency. These tradeoffs are distinct from a full per-pixel perspective pipeline.

## Current development build

The [updated scanline protocol](protocol.md) changes the packet header, lookup tables and shading logic. Use the matching FPGA bitstream bundled with the guest. The internal post-route estimate is 84.51 MHz for the 66 MHz constraint, using 1,133 of 2,304 LUT4s and all four block RAMs. These are tool estimates. The following tests use the updated protocol.

### Full races and scene tests

The 116,956-byte guest (flash CRC32 `76fc446e`) installed over USB and passed boot verification. Each pilot started at the grid and ran three laps without interruption at 48 MHz SPI and a 192 MHz core. Both won with three overtakes, no wall strikes and no quality reductions. FPS includes the countdown. Race time starts after it.

| Course | Race time | Best lap | Frames | FPS | p99 | Worst |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Night Run | 83.63 s | 26.56 s | 3,128 | 36.09 | 29.40 ms | 29.58 ms |
| Red Mesa | 88.02 s | 28.03 s | 3,291 | 36.14 | 29.38 ms | 29.53 ms |

The [per-scene measurements](board-scenes.csv) include two sets of 14 five-second tests. At both speeds, RAM checks bracketed the run. The device compared one cube, two race and one island frame with the CPU reference before each set.

| Workload | 30 MHz SPI | 48 MHz SPI |
| --- | ---: | ---: |
| Native racing, eight presets | 23.20–23.25 FPS | 36.14–36.31 FPS |
| Racing, four of five scene rows | 27.25–27.27 FPS | 41.89–41.98 FPS |
| Racing, half the scene rows | 37.25–37.30 FPS | 56.57–56.73 FPS |
| Beacon Isle, full transfer | 23.51 FPS | 36.24 FPS |
| Beacon Isle, repeated rows | 32.37 FPS | 48.72 FPS |

Both reduced race modes keep the HUD at native resolution. Repeating identical terrain rows improves island throughput by 34% at 48 MHz. LCD waits include draining the last DMA transfer. They do not indicate lost frames. Tests were silent and controlled over USB. Physical input, sound and panel appearance still need confirmation. After the clock experiment, USB-injected keys tested the selector and automatic compact island path on the handheld.

### SPI clock experiment

The [AT32F403A data sheet](https://www.arterychip.com/download/DS/DS_AT32F403A_V2.04_EN.pdf#page=19) specifies 50 Mbit/s SPI. The [clock guide](https://www.arterychip.com/download/APNOTE/AN0082_AT32F403A_407_CRM_Start_Guide_EN_V2.0.4.pdf#page=7) limits APB1 to 120 MHz. The normal 60 MHz SPI option already exceeds the SPI rating. The 62 and 64 MHz trials exceeded both ratings. They are excluded from normal builds.

One unit ran the tunnel preset, half-height tunnel and compact island at each clock. For comparable intervals the table uses the first 16 completed frames of each workload. The normal build used the standard task loop. The diagnostic ran short synchronous batches and returned to 240 MHz before sending each reply. These are brief throughput measurements, not sustained stability tests.

| SPI | CPU | APB1 | Native race FPS | Half-height FPS | Compact island FPS |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 60 MHz | 240 MHz | 120 MHz | 45.00 | 70.43 | 54.87 |
| 60 MHz | 120 MHz | 120 MHz | 41.35 | 47.38 | 28.25 |
| 62 MHz | 124 MHz | 124 MHz | 42.05 | 48.95 | 29.25 |
| 64 MHz | 128 MHz | 128 MHz | 43.91 | 50.57¹ | — |

¹ The device finished 16 frames with no reported render error. The next status check returned zero for battery voltage, so the sweep stopped before the island test. Zero is also the firmware marker for an invalid sample window. The cause was not established. The clock had already reverted. Five subsequent normal-clock readings were 4.106 to 4.112 V.

The diagnostic guest (CRC32 `5cb7568c`) used APB1 at the core clock with SPI3 divided by two. APB2 stayed divided by two. The multiplier and divisor were restored after each trial. The raw display transfer reached 48.78, 50.39 and 52.02 FPS at 60, 62 and 64 MHz, respectively. All eight RAM patterns and cube, race and island comparison frames matched at each rate. Less CPU time for preparing game frames outweighed the improved raw transfer rate.

The normal 240 MHz core with 60 MHz SPI averaged 45.13, 70.77 and 60.54 FPS over the full four-second tests. The standard gaming firmware (CRC32 `7c4bc33b`) was installed afterwards and passed both game launch and return checks. Its default remains 48 MHz SPI.

### Core and SPI clock experiment

On the same unit, raising the core and SPI clocks together improved game throughput by 6.6–7.0% at 256 MHz. The FPGA design stayed the same. These are completed transfers per second. The panel can refresh more slowly.

| Core | SPI3 | Direct LCD | Night Run native | Night Run half-height | Beacon Isle compact |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 240 MHz | 60 MHz | 48.78 | 45.04 | 70.44 | 54.81 |
| 248 MHz | 62 MHz | 50.42 | 46.54 | 72.31 | 56.61 |
| 256 MHz | 64 MHz | 52.05 | 48.15 | 75.07 | 58.64 |

[Frame timings](core-clock.csv) include all 48 requests from the completed sweep. Each throughput run used 16 frames starting at the same preset. Divide 16 times the configured core frequency in Hz by the sum of those cycle counts for FPS. Single-frame checks include verification overhead. At each rate, eight RAM patterns, three scene comparisons and one final RAM pattern matched the reference, covering 921,600 pixels. Timed runs sent pixels to the display without LCD readback.

The first 240 MHz control reset because reserved XMC bits read back as set (`0x0ff00a06`). The corrected diagnostic (`0c82888e`) checked only defined timing fields and passed all three rates. Each request checked flash CRC against the normal-clock reading before and after rendering, restored 240 MHz before replying and reported no USB recovery or stall. APB1 ran at half core speed. Above 240 MHz, APB2 ran at one quarter and the LCD address setup and data phases each gained one clock.

Both overclocks exceed the [AT32F403A's 240 MHz rating](https://www.arterychip.com/en/product/AT32F403A.jsp) and the APB1 limit. Only the diagnostic build accepts these commands. The brief runs do not establish thermal or long-term stability. The original gaming build (`7c4bc33b`) was restored and verified over USB.

### Higher SPI rates with APB1 at core speed

The follow-up used the same comparison patterns and 16-frame batches. The first row is the earlier high-core result for comparison. [SPI timings](spi-clock.csv) cover the two complete runs and the eight successful RAM checks from the second 72 MHz attempt.

| Core | SPI3 | Direct LCD | Night Run native | Night Run half-height | Beacon Isle compact |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 256 MHz | 64 MHz | 52.05 | 48.15 | 75.07 | 58.64 |
| 128 MHz | 64 MHz | 52.02 | 43.84 | 50.53 | 30.27 |
| 136 MHz | 68 MHz | 55.28 | 46.49 | 53.71 | 32.23 |
| 144 MHz | 72 MHz | — | — | — | — |

At 68 MHz, direct transfers improved by 6.2% over 256/64. The slower CPU cost 3.5% in native racing, 28.5% at half height and 45.0% on the island. Both completed configurations passed the RAM patterns and three scene comparisons with zero reported CDC stalls. An invalid battery reading at 240 MHz delayed the 72 MHz test until six consecutive readings were 4.107–4.121 V.

The operator interrupted the first 72 MHz run (diagnostic CRC32 `af336d05`) during the sixth RAM request. After USB reconnection, a fresh diagnostic (`2da3400e`) reported lockout reasons and gave the ADC a full second after delayed battery updates. All eight RAM patterns passed on the second attempt. The cube comparison then failed with error 22, index 27,006 at (126, 84). The CPU expected `0x4eff` and received `0x5eff`, a difference in bit 12. The device returned to 240 MHz and locked out further tests. No 72 MHz FPS was recorded. This isolates a rendering or transfer mismatch without locating its electrical or logic cause. No USB stalls were reported in this run.

SPI3 uses [APB1](https://www.arterychip.com/download/RM/RM_AT32F403A_407_EN_V2.06.pdf#page=62) and a [power-of-two master divider](https://www.arterychip.com/download/RM/RM_AT32F403A_407_EN_V2.06.pdf#page=185) starting at two. With HCLK fixed at 256 MHz, the only master clock above 64 MHz is 128 MHz, requiring APB1 at 256 MHz. That combination was excluded. The 68 and 72 MHz runs kept the same 4 MHz PLL input and selected multipliers 34 and 36.

### Lossless 8-bit return experiment

The [optional indexed build](protocol.md#optional-indexed-returns) improves both native racing scenes by about 60% at 48 MHz SPI. Compact Beacon Isle is faster with RGB565 at this clock. The regular image retains the original renderer.

| Scene | SPI traffic saved at 48 MHz | 48 MHz RGB → index FPS | 30 MHz RGB → index FPS |
| --- | ---: | ---: | ---: |
| Night Run tunnel | 42.4% | 36.05 → 58.16 | 23.15 → 39.17 |
| Red Mesa bends | 41.2% | 36.14 → 57.96 | 23.17 → 38.58 |
| Tunnel half-height | 43.4% | 56.32 → 75.00 | 37.17 → 64.24 |
| Beacon Isle full | 49.2% | 35.56 → 40.76 | 23.37 → 40.54 |
| Beacon Isle compact | 49.1% | 47.60 → 43.40 | 32.24 → 53.22 |
| Textured cube | 19.9% | 35.99 → 44.12 | 22.94 → 28.45 |

[Run data](indexed.csv) includes 64 exact comparison frames and 24 three-second trials on one device, CRC32 `2a4c2b0b`. Both paths used the same image. Core/SPI clocks were 192/48 and 240/30 MHz. Compare columns at the same clock. Automatic detail reduction activated twice in each native racing and full island RGB run at 30 MHz. All 48 MHz runs held detail constant. The pilots advance with time, so individual timed frames can differ. The comparison runs checked 4,915,200 pixels against the CPU reference with no mismatches. Timed runs count completed frame transfers, without panel readback or sustained play testing. USB reported no stalls or recoveries. The original guest (`7c4bc33b`) was restored and verified.

The first version expanded each line after reception. At 48 MHz it gave 49.16 FPS inside the tunnel and 35.68 FPS on the compact island. Overlapping expansion with the next transfer and scheduling terrain columns during short packets helped both. Expansion still took around 2,550 core cycles per tagged row at 48 MHz. Compact terrain rendering already overlaps significant CPU work with the longer RGB transfers.

### Full game replays

Run `bash scripts/gpu_replay.sh 1` for a bit-by-bit simulation of the SPI port with Verilator. This test renders **every simulation tick**, including the initial and final scenes. The normal and compact island runs use the same pilot. The compact test also checks each repeated row against the full image. Across these five runs, all 20,577 frames matched the pixel reference.

| Scene | Frames | Pixels checked | Peak row words of 316 |
| --- | ---: | ---: | ---: |
| Shaded cube | 210 | 16,128,000 | 244 |
| Night Run | 8,664 | 665,395,200 | 252 |
| Red Mesa | 9,103 | 699,110,400 | 248 |
| Beacon Isle | 1,300 | 99,840,000 | 176 |
| Beacon Isle, repeated rows | 1,300 | 99,840,000 | 176 |

The reduced vertical resolution tests replayed both tracks twice more. Night Run passed at 192 and 120 settings with 252 peak words. Red Mesa peaked at 248 and 240 respectively. These 35,534 additional frames check every transmitted row against the reference. Repeated scenery lines deliberately trade vertical detail for fewer packets. A separate DMA model checks how those lines reach the panel. All nine paths together cover 56,111 frames. The cube test was rerun after improving the perspective interpolation.

Including the two solo trials, the full run completed **73,956 frames across 11 paths**. The serial model compares every returned scene row. A repeated display row counts once on the wire, so the frame count times 76,800 overstates the number of pixel comparisons on the reduced paths. The isolated run exited successfully and source hashes stayed unchanged throughout.

The two solo trials slowed down on the second lap to bring the best-lap ghost into view. Their 8,715 and 9,130 frames included a forced low-battery warning. The separate steady pilot finished Night Run in 82.52 seconds with a best of 26.56 seconds, and Red Mesa in 86.93 seconds with a best of 28.03 seconds. Across both circuits, enabling the optional turn guide left car states, lap times and results unchanged.

The encoder passed comparisons at all 321 prefix lengths with 200 payloads each. The independent receiver still checks all 320 words. All 64,000 changed tails were detected. The host test also checks five full frames through Icarus Verilog.

In Windows and Linux reference replays at 20, 30, 40, 50 and 60 Hz, Night Run finished in 83.63 s with seven contacts, Red Mesa in 88.02 s with eight contacts, and Beacon Isle in 12.99 s. The clock stops at the finish. Tick counts also include the race countdown. The grid stress test keeps all opponents close for three lane positions per metre on both courses. It used at most 272 words over 8,880 scenes. A separate 100,000-frame close formation test peaked at 280 of 316 words with zero drops.

The island stress test covered 100,000 player poses and 228,101 edits. All 6,214,628 paired rows matched, with a peak of 236 words. Both stress tests ran under AddressSanitizer and UndefinedBehaviorSanitizer. Reproduce them with `SANITIZE=1 STRESS_POSES=100000 bash scripts/test_gpu.sh`. The expanded checks caught a stale race pointer in the reference fixture. Extending its lifetime through the row loop left both the native frames and the ARM packet capture byte-identical.

### Work per frame

* Beacon Isle now skips shading fully hidden cells and computes the sky gradient once per frame. The 160 by 120 terrain buffers matched the previous version byte for byte across 16,000 seeded poses each with and without fused multiply-add. The median time for 10,000 poses on the development PC fell from 0.998 to 0.636 seconds without fusion and from 0.994 to 0.626 seconds with fusion. These timings include the input and simulation steps, and exclude panel transfers.
* In the eight island fixtures, Unicorn counted 5,958,363 instruction hooks inside `voxel_column`, down from 11,470,538. Reproduce the current count with `python3 scripts/test_gpu_target.py --count-columns` after building the fixture. The count excludes called functions and frame preparation. It cannot predict board FPS. The change costs 416 bytes of flash and leaves the linked BSS size unchanged.

* A solid rectangle now uses one primitive. The opaque HUD masks scenery behind it and terrain runs clear the depth buffer themselves. In the eight highest-quality presets per scene, the rasterizer processed 9.47% fewer span pixels on Night Run, 8.07% fewer on Red Mesa and 46.34% fewer on Beacon Isle. The desktop frames matched at all five replay rates. The current counts are in `fpga/out/gpu/scene-cost.csv` after the host suite.
* The compact island path sends each eligible terrain row once. A model of the firmware and DMA ownership compared all 76,800 pixels per frame at three quality levels, with and without overlapping preparation. Each 500-frame run took 85,868 packets instead of 120,500, a reduction of 28.74%. The LCD still receives every pixel. The launcher now selects the compact island path. Both paths remain available for benchmarking.
* The zero-padding optimization uses 256 additional bytes of tables. In three Linux desktop trials of 2,200 frames each, median scene setup and command encoding time fell from 519 to 217 ms for Night Run, 505 to 206 ms for Red Mesa, 916 to 549 ms for Beacon Isle and 505 to 227 ms for the cube. This excludes SPI transfers and display time.
* A bit mask and literal pixel pairs shrink 94 antialiased glyphs from 6,016 to 3,166 bytes. Every decoded glyph matches the original. The net ARM image saving was 2,784 bytes including the unpacker.

The configuration loader now inflates one sparse image into the existing scratch area. The current route stores 28,949 nonzero bytes and a 14,455-byte occupancy bitmap in one 25,555-byte DEFLATE member. In an earlier same-route comparison the single member reduced the payload from 28,112 to 26,314 bytes. The current ARM binary occupies 117,292 of the 122,880 bytes available to the guest updater. A host test feeds the actual loader output to a bit-by-bit comparator against the routed file. All 115,638 bytes matched (CRC32 `0x26b87b88`). Truncated data, invalid map padding, missing or surplus literals and altered output fail validation. The synthetic fixture exercises the 65,536-byte workspace limit.

### Texture accuracy

The [checkerboard test](../../firmware/tests/gpu_mapping.c) projects a panel made of two triangles, with left and right depth ratios from 1 to 8, both orientations and three base distances. It compares 1,351,680 covered pixels to a separate double-precision perspective calculation. Switching from fixed intervals to adaptive interpolation reduced mean coordinate error from 0.1469 to 0.0483 texels and the worst error from 6.3834 to 0.1911. Checker colors disagreed on 1.321% of pixels, down from 3.507%. Coordinate errors near a checker edge can still change its color.

The cube used about 9% more command tuples across 210 poses. Its busiest line still used 244 of 316 words. SPI transfer size is fixed per line. The extra setup cost remains to be measured on the board.

### Input and audio

A simulated keypad runs the same matrix, debounce and session code as the handheld. It passed both steering directions with throttle or brake, suppressed a phantom MENU and replayed the same steering, braking and pause sequence at frame intervals from 1 to 70 ms across a tick counter wrap. Timed events produced identical car positions, speed and elapsed time.

The 8 kHz mono engine mixer produced 2,664,800 samples with values from 32 to 207, zero clips and zero underruns under simulated 16.6 to 50 ms refill intervals. The test also forced starvation and checked recovery. All five island cues returned to silence. Physical sound, simultaneous keys and input latency remain unverified on this version.

### Compiled guest against the FPGA model

The 32 target fixtures use 16 racing presets, eight island snapshots and eight cube poses. These include the turn guide on alternate race presets. The compiled Thumb guest, emulated with Unicorn, matched the native reference on all 7,744 packets and 2,457,600 pixels. Verilator then returned the expected pixels over the simulated SPI port. Corruptions of the last pixel, payload, checksum and drain word were detected, along with truncated and overlong capture files. The deepest observed harness stack write was 2,236 bytes. This excludes the operating system, interrupts and board drivers.

All 7,680 simulated USB readback rows matched the fixtures. An extra test delayed the capture header by 51 ms and confirmed that neither pilot advanced. The PNG exporter preserved all 65,536 possible RGB565 values through conversion and back.

The desktop comparison enables fused multiply-add to match ARM rounding. With fusion disabled the same 32 scenes still had identical pixels, but a few fixed-point cube coordinates changed by one unit. This is why the packet test checks the compiler target before comparing bytes.

### Timing and recovery checks

* A bounded sine and cosine approximation saved 2,272 bytes in a same-source ARM build comparison. Across 5,054,633 angle pairs, maximum component error was below 0.000000085 against double precision. Comparing every tenth tick in the reference replays changed 26 pixels across 1,968 frames. The finish times and terrain for all 65,536 map seeds matched.
* On battery, the low-battery HUD appears at or below 3.50 V or when the raw low counter starts. It clears by 3.60 V once the counter is clear, or when charging begins. The warning can change while paused. The existing critical stop remains active.
* An interrupted header used to leave a valid row acknowledgment visible to a later request. The SPI test now exercises headers interrupted after 1 to 64 clocks, a valid status read and 1 to 17 stray clocks after a complete row. Only the exact transfer kept its acknowledgment.
* The backup simulator reads 512 cache chunks and 4,096 internal flash chunks, including a trailing console prompt. The installer emulator runs five successful installations and ten fault or rejection cases. The controls harness also runs both three-lap pilot commands through the C session handler. The 14-scene acceptance script runs through the same command handler and the firmware presenter at both simulated clock settings, once with status polling and once without. The model defers display DMA reads to detect early reuse of a row buffer. Its 25 ms frame period is synthetic.

## USB limitations observed

A Windows CDC read stalled when a status line ended on exactly 192 bytes. Ending with a short packet fixed that case. Multiple SRAM updates then booted and matched their flash CRCs. A later remote key test left the serial port visible but unresponsive to writes. After Windows enumerated the port again, the old guest reported 144,324 Beacon Isle frames over roughly 76 minutes at the 192 MHz core setting, with no reported rendering errors or stalls. The island was running in interactive mode without a player. A subsequent stop request lost its reply. This suggests the renderer kept running during the first communication outage. The cause of the USB failures remains unconfirmed.

The GPU build now shares OpenScope's missing OUT completion handling and stalled IN recovery. The guest drains replies before clock changes and discards incomplete commands, synthetic keys and staged updates on a USB session change. The Python controls test passed 100 simulated launches and returns through the C command handler. The separate ARM driver fixture exercised 1 to 64 byte receives, including a lost completion across a tick wrap, pending interrupts, a normal completion during recovery, endpoint rearming, DTR close and reopen, suspend, reset and transmit drain. It runs the compiled guest and vendor class handler with a register model. This checks software state transitions, without modeling interrupt latency or electrical behavior. After re-enumeration, the 116,956-byte guest passed one handheld launch and return per game using remote key injection. The controller changed camera, dug and replaced a block, selected the second course and toggled Time Trial. After both complete races, CDC reported zero stalls, recoveries or reconnects. Longer hardware testing is needed to rule out recurrence. Never repeat an unacknowledged apply command blindly.
