# GPU 2.0 on the 2C53T

The [implementation plan](gpu-2-plan.md) set a 30 FPS target for a 320 × 240 arcade racer with sound. On one handheld at the default 240 MHz core and experimental 60 MHz SPI3, all 16,960 presentations across four three-lap runs finished within 33.33 ms. The frame rate is uncapped. These numbers include the LCD DMA drain. They measure completed transfers, not panel refresh or VSync.

| Night Run | Red Mesa |
| --- | --- |
| ![Sunset over the starting straight](gpu2/night.png) | ![Desert road with three opponents](gpu2/mesa.png) |
| ![Night Run with illuminated tunnel walls](gpu2/tunnel.png) | ![Turning past sandstone formations](gpu2/canyon.png) |

These are separate USB captures of the FPGA return pixels after the MCU adds the distant sky. The device compared each raw row against its scalar renderer. No screenshot transfers ran during timing. The panel itself and sound quality still need a hands-on check.

## Three laps with audio

| Course and mode | Frames | FPS | Lowest full second | p50 ms | p95 ms | p99 ms | Worst ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Night Run race | 4,185 | 48.30 | 41 | 20.6 | 23.2 | 24.4 | 25.97 |
| Red Mesa race | 4,273 | 46.93 | 41 | 21.2 | 23.6 | 24.9 | 26.53 |
| Night Run trial | 4,207 | 49.18 | 45 | 20.4 | 22.2 | 22.9 | 24.49 |
| Red Mesa trial | 4,295 | 47.75 | 44 | 20.9 | 22.7 | 23.5 | 25.24 |

The [raw run counters and histograms](gpu2/races.jsonl) cover the countdown through the first finish frame. Percentiles use upper edges of 100 µs bins. Worst time comes from the cycle counter. Full-second counts use aligned windows. The pilots ran the normal 100 Hz simulation, native row mode, highest quality, indexed returns and 8 kHz mixer. No SPI, DMA or game errors, quality changes, clipped samples or audio underruns were reported. The `stalls` counter measures waits for the LCD buffer. Each wait is included in the timing.

The races finished in 8,363 and 8,802 driving ticks, with seven and eight contacts. Trials took 8,252 and 8,693 ticks. Automated trials use their own volatile ghost bank. The USB `race` command reports the player's separate record so it remains zero after these tests. The host trial harness checks each best-lap record and ghost replay independently.

The largest scene used 624 primitives and the busiest row had 89 active. Packets peaked at 284 of 316 usable words. The four runs rebuilt 29, 51, 10 and 6 crowded rows before transmission. The cheaper retry suppresses some decorative geometry and replaces detailed surfaces with flat colors. It preserves the native row count. The first upload took 2.33–2.35 ms for each 18-packet pack. No further uploads were necessary during these races. Wire traffic averaged 93,689–101,076 bytes per direction per frame, down from 156,168 for 241 full transactions.

## Presets and controls

[Device measurements](gpu2/measurements.csv) cover the four complete runs and the 14 four-second presets at each clock setting. Timed presets are silent. All three profiles use the same firmware. Only the default was used for continuous races.

| Core / SPI | Native race FPS range | Worst native p99 | Beacon Isle compact FPS |
| --- | ---: | ---: | ---: |
| 240 / 60 MHz | 42.83–50.74 | 26.30 ms | 53.61 |
| 192 / 48 MHz | 34.10–40.43 | 33.01 ms | 42.65 |
| 240 / 30 MHz | 31.48–34.82 | 33.55 ms | 32.00 |

The 30 MHz profile averaged above 30 FPS in each scene, but both starting grids exceeded the 33.33 ms p99 goal. Use the higher rates for more timing margin.

The script also compares two RAM patterns, the cube, two race frames and the island at each rate. USB key injection exercised both games, all three vehicles, the rotating preview, course and mode selection, detail control, countdown skip, pause, resume, island editing and mute. During one sequence of back-to-back screenshots the battery value briefly read zero. The host declined the next capture until telemetry recovered. This did not occur during the timed races.

## What shipped in the package

- [FPGA and wire format](protocol.md) with four resident 32 × 32 pages, 128 RGB565 colors across eight light ramps, signed per-pixel light increments, mixed flat and material tokens, and RGB565 for incompatible spans.
- [Asset compiler](../../assets/racer/README.md) with original tiles, two 512 × 56 panoramas, course markers and a quantized sign mesh. A fixed per-course pack avoids page replacement during a lap.
- A banked road, chase camera, lamps, guardrails, signs, checkpoint and overpass geometry, directional sky scroll, lighting transitions, tire marks, exhaust, dust and impact particles. Three body styles share the existing handling model. Animated wheels, lamps, reflections, a tachometer, gear and bend display give feedback without covering the road.
- The [selector](gpu2/grid.png) previews the car on the actual course. UP and DOWN change the car. LEFT and RIGHT change the track. TRIGGER switches race type. OK starts and a second press skips the countdown. SELECT changes scene density. SAVE toggles measurement overlays.

The implementation uses a simpler fixed asset set than the maximum proposed in the plan. It uses a dedicated distant asphalt tile, flat faceted walls and a CPU panorama. The compiler can also export two smaller mip levels for asset review. Runtime sub-tile sampling, dynamic page replacement, textured wall masks, an FPGA panorama comparison and a band-by-band cost predictor remain outside this build. The renderer uses distance limits, queue checks, LOD hysteresis and measured row retries. The two original tracks and 10 ms physics step are unchanged. The earlier build at `17adf08` is the fixed-camera comparison point.

## Verification and reproduction

ARC3 generation 6, 170,616 of 446,464 bytes used, CRC32 `ae02dfdb`. Package SHA-256 `8b59394a68aceb76a3eb548c27e258f60a4acfe9678aff69b5300089c100bfa6`. The app and FPGA were updated through the existing manager. Trial boot verified FPGA capability, a coordinate pattern and running keys before acceptance. No manager replacement was needed. Rollback and failure cases were tested offline.

- Place and route used 1,604 of 2,304 LUT4s and all four block RAMs. Estimated clock limit 80.12 MHz against 66 MHz required. This is a timing estimate, not the tested SPI speed.
- The linker left 36,920 bytes between `end` and the stack boundary. The game task had at least 3,329 words of remaining stack in the default presets. The emulated ARM renderer's deepest stack write was 2,852 bytes. Neither result measures the separate interrupt stack.
- Host tests passed 8,880 crowded poses, 100,000 randomized close formations and 10,000 boundary cases at up to 284 words with no dropped rows. Both indexed and RGB fixtures rejected a bad acknowledgment after each of the 18 resource packets and reloaded the pack. Also checked six DMA overlap and quality combinations, 600 poses at three row densities, sanitizer runs and five Icarus frame traces.
- The ARM harness matched 8,032 host packets. SPI replay matched 2,457,600 pixels from 32 scenes. Additional indexed Verilator replay covered the cube, both island paths, both tracks at all three densities and both time trials. Windows headless replay preserved lap times across 20, 30, 40, 50 and 60 simulated FPS.

Build and test as in the [guide](README.md#building). The extended host commands below use the executable produced by `scripts/test_gpu.sh`.

~~~sh
fpga/out/gpu/grid 100000
fpga/out/gpu/grid 10000 edges
GPU_JOBS=4 bash scripts/gpu_replay.sh 180
python3 scripts/test_gpu_arcade.py
~~~

For a matching installed build with an idle launcher, stable USB power, disconnected leads and no other serial clients, replace SERIAL with the device serial and use an empty results directory. The race pilot plays audible effects.

~~~sh
python scripts/gpu_drive.py SERIAL results/races.jsonl 0 1 2 3
python scripts/gpu_controls.py SERIAL
python scripts/gpu_games.py SERIAL results/scenes60 --speed 60 --seconds 4
python scripts/gpu_games.py SERIAL results/scenes48 --speed 48 --seconds 4
python scripts/gpu_games.py SERIAL results/scenes30 --speed 30 --seconds 4
python scripts/gpu2_report.py results results/measurements.csv
~~~
