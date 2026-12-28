# GPU 2.1 on the FNIRSI 2C53T

Select **Night Run** in the launcher. Choose **Pine Park** with LEFT or RIGHT and pick a car with UP or DOWN. OK starts the countdown. Press OK again to skip it.

| Pine Park grid | Through the bend |
| --- | --- |
| ![Falcon GT, grandstands and the starting grid](gpu21/grid.png) | ![Chase view with the track banked to the right](gpu21/bend.png) |
| ![Front three-quarter view of the car against the painted kerb](gpu21/front.png) | ![Rear trackside camera looking past the guard rail](gpu21/rear.png) |
| ![Night Run with the new car in city traffic](gpu21/night.png) | ![Red Mesa checkpoint and the new livery](gpu21/mesa.png) |

These are USB captures of the handheld's rendering pipeline, including the final car and sky layers. They show the pixels sent for display. They cannot establish panel timing, tearing or speaker quality.

## Replay controls

**CH1** opens a rolling replay after the first two samples. **CH2** swaps between approaching and departing trackside views. **OK** or **CH1** exits early. The camera returns to the original race, pause or results state when it reaches the end of the tape.

The recorder samples the player's distance, lateral position, steering, speed and brake state at 20 Hz. A 300-entry ring uses 2,400 bytes of SRAM. The renderer interpolates between samples and leaves the 100 Hz physics state frozen. The replay shows the player alone, without rival trajectories or sound. It never writes to the lap ghost bank. Starting a new race replaces the tape.

## Rendering

* The FPGA shades the track and rasterizes the scenery and rival cars. Three asphalt resolutions share two pages. Bent road spans sample a perspective projection at their boundaries. Ordered dithering interpolates light levels. The verge changes every 160 metres with four uploads in place of a complete 18-packet refresh.
* The MCU expands indexed returns, fills the skyline and draws the camera car before LCD DMA. A scanline mask selects the panels crossing each row. One row of depth values handles overlapping glass, body panels, tyres and wing supports. Perspective interpolation uses at most 12 pixels per interval.
* Three original liveries share the glass, reflection and wheel textures. The reflection is a moving, precomputed environment strip. The tyre rotation follows distance. A soft contact shadow darkens the road under the car. Distant rivals keep the smaller geometry renderer.
* The [art compiler](../../scripts/gpu_art.py) generates the RGB565 maps and course packs. See the [wire protocol](protocol.md) for the filtered material command.

## Three laps on the handheld

The installed ARC3 package is 259,020 bytes with CRC32 `660bd5d1`. It leaves 187,444 bytes free in the 436 KiB game region. SHA-256 is `8e0af28e23ac952980692e886b7a2a36f44b62d0881d59973c7a8a4c8134c931`.

The same automated driver ran three laps from countdown through the first results frame, at 320 × 240 with sound, a 240 MHz CPU and 60 MHz SPI. The SPI setting is above the manufacturer's rating. FPS counts completed frame transfers. The timing includes LCD buffer waits. It does not measure optical refresh.

| Circuit | First build FPS | Installed FPS | Lowest full second | p95 ms | p99 ms | Worst ms | Over 33.33 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Night Run | 37.24 | 40.96 | 35 | 27.4 | 29.1 | 30.52 | 0 / 3,550 |
| Red Mesa | 36.64 | 40.16 | 35 | 27.4 | 28.9 | 30.97 | 0 / 3,657 |
| Pine Park | 34.41 | 35.64 | 31 | 31.0 | 32.6 | 36.76 | 17 / 3,272 |

[Initial runs](gpu21/first.jsonl) and [installed runs](gpu21/races.jsonl) include 100 µs histogram bins, hardware counters and audio status. The second build bins the player car panels by row and speeds up the RGB565 compositor. Across 81 PC previews the two versions returned identical pixels. Both runs covered the same race distances and simulation ticks. These are single runs on one instrument.

The installed build completed 10,462 of 10,479 frames within the 30 FPS budget. All three courses cleared 30 FPS in each measured full second. Pine Park exceeded the earlier 30 ms p95 goal by 1 ms. The quality controller changed scenery detail twice on that course. The encoder rebuilt 1,153 crowded rows with fewer decorations, before transmission. The other two courses required no quality changes or row retries. Each run uploaded 18 initial packets plus 30 four-packet verge replacements. No transfer errors, audio underruns or clipped samples were reported.

## Short scene checks

The [18 four-second tests](gpu21/scenes.json) ran without audio at 60 MHz SPI. Native racing scenes ranged from 32.29 FPS on the Pine Park grid to 45.20 FPS on the results screen. Approaching and departing cameras averaged 38.71 and 43.09 FPS respectively. Beacon Isle measured 37.06 FPS in the normal test and 35.88 FPS on the compact path. See the [run configuration](gpu21/run.json) and [frame intervals and comparison results](gpu21/trials.jsonl).

The scope accepted USB key events for selecting Pine Park, driving, replaying, changing camera and resuming. Race ticks stayed frozen during playback and advanced on exit. The first build's USB captures of the Pine Park grid approach and the front and rear camera presets matched the installed build byte for byte. The first update's verification encountered a stale Windows serial handle during restart. A separate read verified the installed package. The updater now retries read-only verification after a transport error and never resends the flash command.

## Validation

The FPGA build used 1,633 LUT4s and four block RAMs. Place and route estimated 77.57 MHz against the 66 MHz constraint. The embedded bitstream occupies 34,074 bytes and expands to 115,638 bytes. The renderer clock estimate and the SPI link rate are separate figures.

All 40 compiled ARM scenes matched the native reference, including both new camera angles. Verilator reproduced 10,104 packets and 3,072,000 pixels before MCU composition. The presentation harness checked all 9,600 snapshot rows with the compositor enabled. The Windows preview ran the same three courses at five presentation rates. The checks also covered wrapped tape playback, frozen race and ghost state, recovery from interrupted uploads and three independent best laps.

## Reproduction

From an idle managed Arcade launcher, with USB connected and no other serial client open, use the device serial in place of SERIAL. The controls check injects button presses. The races run with sound. Save results to a new filename.

```powershell
python scripts/gpu_controls.py SERIAL
python scripts/gpu_drive.py SERIAL races.jsonl 4 0 1
python scripts/gpu_games.py SERIAL scenes60 --speed 60 --seconds 4
python scripts/gpu_capture.py SERIAL racecheck 23 front.png
```

Race presets 16 through 20 cover Pine Park. Presets 21 and 22 show the same recorded moment from the two cameras. Preset 23 is a closer front view. Modes 4 and 5 of `drive` select the Pine Park race and time trial.
