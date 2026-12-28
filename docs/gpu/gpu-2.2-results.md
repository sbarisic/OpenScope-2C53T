# GPU 2.2 on the 2C53T

| WMB 60E on the handheld | Rear quarter in the host renderer |
| --- | --- |
| ![Silver WMB 60E at the stage selector](gpu22/wmb.png) | ![Curved rear glass and wraparound lamps](gpu22/quarter.png) |

Start Ridge Run with CH1. UP and DOWN change cars and start a rotating view. Select the silver **WMB 60E** and press OK. Three presses of MOVE while driving bring up the cockpit camera. The two other cars retain the smaller panel model.

## Where the detail goes

The [sedan](../../firmware/src/gpu/sedan.inc) uses five horizontal contours around each end, eight canopy stations and ten sections per visible wheel arch. The side glass follows the roof line. The front wheels steer, the hubs rotate and suspension travel moves each wheel independently. The [paint and glass](../../scripts/gpu_art.py) include a dark window surround, split spokes, fender vents, occupants, lamp clusters and four exhaust tips. The car is an original interpretation of the supplied E60 references. Its handling parameters are approximate.

The CPU submits 204 quads on the selection screen and 150 in the straight chase fixture. That corresponds to 408 and 300 triangles if split. The [car pass](../../firmware/src/gpu/hero.inc) draws the quads directly, with per-row visibility masks and a single row of depth. It runs after the indexed SPI return. The scene triangle counter excludes these quads. Culling removes the centre of the far bumper and the hidden lower side panels. The two outer strips of the visible corner stay in place as the camera passes the side view. The car stays at full detail when the renderer reduces roadside and weather effects.

The [FPGA](../../fpga/rtl/gpu_span.v) accepts [compact horizontal spans](protocol.md) with lighting gradients, wrapped textures and optional checkerboard coverage. These use four words for setup instead of eight. Rows that fit the indexed packet can return two pixels per 16-bit word. The MCU still handles the panorama, car, instruments and weather.

| Pine Ridge | Copper Pass |
| --- | --- |
| ![Gravel from the chase camera](gpu22/pine.png) | ![Cockpit with tachometer and wheel](gpu22/cockpit.png) |
| **Bridge approach** | **Frost Valley** |
| ![Bonnet camera approaching the bridge](gpu22/bridge.png) | ![Snow stage countdown](gpu22/snow.png) |

## Drift handling check

The [optional Drift setting](README.md#drifting-the-wmb-60e) ships in the 391,464-byte guest with CRC32 `62018059`. A host test started the WMB at 14 m/s, held throttle through a 380 ms right turn and 300 ms of left countersteer, then lifted at 700 ms. Peak body sideslip was 2 degrees with traction control, 2 degrees with traction control off and 10 degrees in Drift. The last run registered 330 ms of sliding and recovered without hitting a wall.

A separate USB input test on the 2C53T entered the turn at 11.59 m/s and reached 10 degrees of sideslip. The longest observed slide counter was 260 ms. The car returned to zero indicated sideslip with no damage. Turning Drift off restored traction control. The short interactive run included pauses and recorded 204 frames in 5.55 seconds with no audio underruns. The full-stage benchmarks below predate Drift.

## Rear quarter correction

The updated guest (`f9fa28d2`, 389,480 bytes) uses one tapered lens profile for both sides and the rear. The asset compiler maps the shoulder crease between the two texture scales. The boot lip now follows the curved edge of the body and the side tips light under braking. This build retains the 240/60 MHz configuration. The fast section ends at `0x0801cbac`.

Nine presets changed in the host renderer (0, 1, 2, 8, 9, 16, 17, 20 and 23). Fresh USB captures of all nine matched the complete rendered frames pixel for pixel. The selection, Pine Ridge and Frost Valley images above are from the revised guest. The angled preview comes from the host renderer. The [600 m chase practice run](gpu22/quarter-practice.jsonl) averaged 36.95 FPS with a slowest second of 33 FPS, one frame over 33.33 ms and no audio underruns.

## Performance before the rear quarter correction

One 2C53T, 240 MHz CPU, above-rated 60 MHz SPI3, native 320 × 240, indexed returns, sound on and automatic gears. The benchmark pilot drove the WMB 60E with the chase camera on each complete stage. The last run used the cockpit camera on the 600 m practice stage. Timing includes the countdown and ends at the finish. FPS counts completed transfers to the panel.

| Stage | Frames | Mean FPS | Slowest second | p95 ms | Worst ms | Over 33.33 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Copper Pass | 5,820 | 35.03 | 30 | 31.7 | 36.88 | 64 |
| Frost Valley | 6,263 | 35.50 | 34 | 29.3 | 32.42 | 0 |
| Pine Ridge | 5,524 | 36.15 | 32 | 29.4 | 35.06 | 2 |
| Practice, cockpit | 2,329 | 49.75 | 45 | 22.0 | 25.90 | 0 |

Across 19,936 frames in 542.2 seconds, 66 frames (0.3%) took over 1/30 s and none took over 40 ms. The frame rate was uncapped. The game adjusted scenery detail five times on Copper Pass. Both other stages and the practice run kept full detail. There were no reported game faults, USB recoveries, missed audio samples or clipped samples. The top-level stalls counter includes LCD DMA waits. USB stalls are counted separately.

See [raw timings and histograms](gpu22/stages.jsonl). The slowest second counts frames in a completed one-second interval. The 95th percentile uses the upper edge of a 100 µs histogram bin. The measurements exclude physical panel tearing and panel refresh.

## Fast flash placement

The initial dense build (CRC32 `b986fe12`) placed `encode_line` at `0x080287bc`, beyond the [measured fast window](../experiments/2026-12-16-95-flash-zero-wait-window.md). It presented 2,973 Copper Pass frames in 166.22 s, spent 92.02 s in row preparation and missed 12,701 audio samples. The test rejected the run at the audio check. SPI completed with no reported pixel transfer fault.

The [guest linker](../../firmware/ld/at32f403a_guest.ld) now puts the managed Arcade renderer, SPI pipeline, sound mixer and frequent interrupt handlers in the fast region. The [build](../../firmware/gpu.mk) uses `-O2` for race and raster code with a local `-O3` override on the car row loop. On the benchmarked build the encoder starts at `0x0800a854` and the fast section ends at `0x0801caf4`. The [ARM test](../../scripts/test_gpu_target.py) checks hot symbols against the section boundary. On the same stage, average row preparation fell from 30.95 to 7.31 ms per frame and the missing sample count fell to zero. This comparison combines placement and compiler changes.

## Clock tradeoff

The [earlier clock sweep](benchmark.md#core-and-spi-clock-experiment) used Night Run. Both clocks rose together from 240/60 MHz to 256/64 MHz and native throughput went from 45.04 to 48.15 FPS. The highest SPI frequency that passed those short checks was 68 MHz. That configuration ran the core at 136 MHz and delivered 46.49 FPS. At 72 MHz the cube comparison returned an incorrect pixel. These tests do not establish sustained stability or predict Ridge Run performance. The denser car adds CPU work without adding SPI commands.

Copper Pass averaged 81,269 wire bytes per presented frame. Dividing by the wire rate gives 10.84 ms at 60 MHz, 10.16 ms at 64 MHz and 9.56 ms at 68 MHz. Even with the CPU unchanged, 68 MHz saves about 1.27 ms of shifting per frame. The CPU overlaps some of this with drawing. Total presentation time averaged 28.55 ms at 240/60 MHz. With a 256 MHz core, the SPI3 divider allows 64 MHz and the next step up is 128 MHz. There is no 68 MHz setting at that core speed.

## Reproduce the checks

With the managed guest running and both games idle, use `python scripts/gpu_drive.py SERIAL runs.jsonl 1 4 0 9` to repeat the stages in log order. Use a new filename. Keep the handheld at the launcher with sound enabled and leave the buttons alone during each timed run.

The [host renderer](../../firmware/tests/gpu_race.c) can also draw each complete preset. On an FMA-capable Linux host, run the following after building Arcade. Use 0 through 23 for the preset number. Each output is a 320 × 240 little-endian RGB565 frame. The rear quarter above uses the rotating preview at position 40.

```sh
G=firmware/src/gpu
gcc -DGPU_RALLY -I"$G" -Ifirmware/build/arcade -march=native -ffp-contract=fast -O2 \
    firmware/tests/gpu_race.c "$G/race.c" "$G/raster.c" -lm -o /tmp/gpu-race
/tmp/gpu-race --preset 0 > host.rgb
/tmp/gpu-race 0 a s40 > quarter.rgb
python3 scripts/gpu_capture.py SERIAL racecheck 0 device.rgb
cmp host.rgb device.rgb
```

## Original GPU 2.2 verification

The benchmarked guest used 389,288 of 446,464 bytes in the application region. Its package CRC32 is `ca640a42`. The FPGA payload expands from 35,392 bytes to 115,638 bytes for configuration, CRC32 `5eb4a51c`. Place and route reported 80.39 MHz for the 66 MHz render constraint.

* The host rally tests drew 5,076 scenes with CPU compositing. They covered the initial selection, 180 preview positions and all nine car and stage combinations. Peak row size was 284 words. 321 rows used a cheaper encoding and no commands were dropped.
* The ARM replay matched 10,104 native packets across 40 scenes. The SPI simulation matched 3,072,000 pixels before compositing. These tests cover the FPGA path separately from the CPU car.
* All 24 USB rally presets matched the host renderer after compositing, covering 1,843,200 RGB565 pixels. Snapshots run separately from timed indexed gameplay. The five handheld images on this page are presets 0, 2, 11, 5 and 17 in reading order. Their speeds and times come from preset states.
* USB key injection checked both games. Ridge Run passed car and stage selection, event and transmission changes, countdown, pause, all four cameras, recovery, pace notes and replay. Beacon Isle passed movement, builder mode, digging and replacement. Both returned to the launcher.
