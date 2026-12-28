# Ridge Run on the 2C53T

The [driving guide](README.md#driving-ridge-run) covers events, cameras, pace notes and buttons. This build replaces the circuit racer in managed Arcade. The GPU 2.1 hardware interface, Beacon Isle and the ARC3 update manager stay in place.

![The three routes and their elevation profiles](rally/stages.svg)

The maps use the compiled road stations. Each panel is scaled to its own bounds. S and F mark start and finish. The first 600 metres of Pine Ridge double as the practice road.

## Hardware

The managed package has 296,572 bytes and CRC32 `99ae64a0`. It grew by 37,552 bytes over the circuit build and leaves 149,892 bytes in the 446,464-byte slot. The linked application uses 205,976 bytes of BSS and 504 bytes of initialized data. The existing display pipeline still works one row at a time. No second framebuffer is allocated.

The scope ran at 240 MHz core and 60 MHz SPI. This SPI profile is above the rating. All benchmark runs used indexed returns, native 320 × 240, sound enabled, the AWD car, automatic gears and a separate volatile benchmark bank. The pilot only supplies the accelerator, brake and steering inputs. It uses road curvature ahead to choose a target speed. The player gets no automatic steering.

| Run | Frames | FPS | Slowest second | p95 ms | p99 ms | Worst ms | Mean / peak physics µs |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Pine Ridge | 6,342 | 42.18 | 40 | 24.8 | 25.7 | 27.27 | 43.0 / 70.8 |
| Copper Pass | 6,803 | 41.03 | 38 | 25.8 | 26.6 | 28.46 | 43.2 / 70.2 |
| Frost Valley | 6,668 | 39.07 | 37 | 27.1 | 27.7 | 29.06 | 42.7 / 69.3 |
| Practice chase | 1,903 | 42.18 | 40 | 24.9 | 25.8 | 27.47 | 42.5 / 69.1 |
| Practice bonnet | 2,455 | 54.43 | 51 | 19.3 | 20.1 | 21.38 | 42.8 / 69.6 |
| Practice bumper | 2,599 | 57.64 | 54 | 18.3 | 19.2 | 20.52 | 42.9 / 69.1 |

Across 26,770 presented frames there were no frames over 33.33 ms, quality changes, transfer failures, CDC recoveries, mixer underruns or clipped samples. The busiest dispatch had 3 simulation ticks due. These are elapsed 10 ms ticks since the last dispatch. The solver timing excludes the pilot and renderer. The reported minimum stack margin was 3,508 words.

The three stages took 2:27.345, 2:42.801 and 2:47.641 in the game. All three practice cameras gave the same finish time of 42.078 seconds. The driver went through all 80 full-stage gates with no penalties. The pilot went airborne and landed once on Pine Ridge. See the [raw hardware log](rally/stages.jsonl) for the full 100 µs histograms and counters. Percentiles use the upper bin edge and include the countdown.

Copper Pass used a simpler encoding on 237 scanlines and Frost Valley on 903 when a row approached the packet limit. The top-level stalls counter includes waits for LCD DMA completion. The USB counters are separate. The graphics path treats a skipped command as error 23.

## Controls and hardware captures

USB key injection on the final guest verified both launches, island digging and building, event and car selection, countdown, pause, recovery, note switching, camera selection and replay. A separate [input drill](rally/drill.json) exercised reverse, manual shifts, ABS, traction control, sound and the handbrake. The reported longitudinal velocity reached −3.29 m/s in reverse. PRM plus RIGHT reduced it from 4.97 to 3.49 m/s in a separate forward test. Scan losses and all three CDC error counters were zero. The test stopped the game explicitly and returned to the launcher.

| Stage selection | Jump call |
| --- | --- |
| ![Stage selection](rally/grid.png) | ![Approaching the gravel crest](rally/jump.png) |
| **Bonnet view on the bridge** | **Trackside replay** |
| ![Pine Ridge bridge](rally/bridge.png) | ![Frost Valley village](rally/replay.png) |

These are USB captures of reproducible scene presets. The displayed times and speeds are fixture values. The timed runs above used continuous simulation.

## Simulation and data layout

* [Vehicle and event logic](../../firmware/src/gpu/rally.inc) runs in 10 ms increments. Each wheel samples surface, camber and height, then contributes longitudinal and lateral forces under a shared grip limit. The body can rotate and leave the road independently of its progress. Wheel loads also drive compression, unloading and landing. The torque model uses a fixed axle split, equal left/right drive torque, launch slip and a timed power cut for shifts. Gearbox and tyre parameters are provisional.
* [Stage compiler](../../scripts/gpu_routes.py) integrates eased bends, elevation and banking, checks bounds and route separation, and emits 2,003 fixed-size stations directly into MCU flash. An index every 4 m allows constant-time road queries. The stage compiler checks that quantizing each horizontal position moves it less than 71 mm. Four metres was adequate here, so there is no variable-density chunk decoder. Only neighbouring segments compete for progress. Directional gates are spaced 100 m apart.
* [Renderer](../../firmware/src/gpu/rally_view.inc) clips the road at the camera and keeps up to two intervals per row. It submits textured spans and scenery to the FPGA and finishes car panels and instrument text on the MCU. Road signs, trees and barriers use station-based approximations for contact. The renderer is limited to the local stretch of road. Complex junctions, arbitrary terrain meshes, deformable ground and a full rollover model are outside this build.
* [Replay](../../firmware/src/gpu/rally.inc) holds 300 quantized poses at 20 Hz. It reconstructs position from station and offset and records yaw, heave, pitch, roll, brake state, speed and four coarse travel values. There is one 8 m resolution ghost per stage, with best times and splits per car and stage. Replays, records and damage live in RAM.

## Offline checks

The [host driving tests](../../firmware/tests/gpu_rally.c) complete the three-stage event with each drivetrain. They check all nine finishes, gate ordering, split grip, pause, recovery, false starts, manual shifts, handbrake lock, reverse, airborne wheels, damage and service. The sanitizer run rendered 4,893 sampled scenes with 481 simplified row retries, a 292-word peak and no dropped geometry. The PC pilot gave identical finish times within one build at 20, 30, 45 and 60 Hz. Windows also completed the separate 20, 30, 40, 50 and 60 Hz preview test. Different compilers can produce small timing differences.

| Simulated test | Pine Ridge | Copper Pass | Frost Valley |
| --- | ---: | ---: | ---: |
| Brake from 18 m/s to 0.4 m/s or less | 20.42 m | 16.77 m | 26.49 m |
| Instantaneous radius after 0.9 s at full steering input from 12 m/s | 19.76 m | 14.32 m | — |
| Yaw after 0.9 s braking across the road edge | −0.140 rad | −0.090 rad | — |

These tests start on the actual virtual stages, so grade varies along with surface. In the scripted handbrake and countersteer drill, lateral speed fell from 0.736 to 0.045 m/s on gravel and from 0.442 to 0.010 m/s on tarmac. The [handling trace](rally/handling.csv) records the inputs, wheel slip, load, surface, steering, RPM and yaw rate. On the RWD car at 12 m/s with traction control off, lifting after 0.35 seconds raised the yaw rate at 0.9 seconds from 0.297 to 0.397 rad/s. These are behavioural checks of the simulator. No real vehicle telemetry was used to fit the tyres or drivetrain.

The ARM fixture matched all 10,104 packets and all pixels across 40 scenes against the native reference. RTL replay checked 3,072,000 pixels through simulated SPI. The deepest ARM fixture stack write was 3,188 bytes. The controls bridge, legacy circuits, island, update and transport regressions passed.

## Reproduce

From the repository root, follow the [build instructions](README.md#building). The main test suite produces `fpga/out/gpu/handling.csv`. The PC preview can reset to six practice locations with F4–F9. Connect the handheld at the launcher, leave sound enabled, release all buttons and keep other USB clients closed. Replace SERIAL with the device identifier.

```sh
python scripts/gpu_drive.py SERIAL fresh.jsonl 0 1 4 6 7 8
python scripts/gpu_controls.py SERIAL
```

The device tests cover the three stages separately and compare cameras on the proving ground. A human driving check is still needed for simultaneous physical key presses, steering feel, slide recovery, pace-note timing, speaker audibility and visible tearing. Try the full service sequence by hand as well. The PC runs cover championship progression.
