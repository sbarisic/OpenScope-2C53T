# Rally simulator for the 2C53T

## What the first playable build should feel like

Start a timed gravel stage alone. Brake before a downhill left, feel the rear go light as you lift, turn in, catch the slide with opposite lock and use the throttle to straighten the car. Carry too much speed and the car runs wide. Put two wheels on the grass and the braking line changes. A missed hairpin may require reverse.

That sequence is the first acceptance test. Build it on a short test road before investing in three finished stages. Use original roads, cars, liveries and sounds. Keep Beacon Isle, the launcher and the managed Arcade updater intact.

## Starting point and constraints

The [GPU 2.1 board tests](gpu-2.1-results.md) measured 35.64–40.96 FPS over three laps at 320 × 240 with sound. Pine Park reached 32.6 ms at the 99th percentile. Its mean frame time of 28.1 ms leaves about 5.3 ms on average, with much less margin in the slow frames. There is no measured rally performance yet.

| Resource | Current baseline | Rally target |
|---|---|---|
| Simulation | Fixed 100 Hz | Keep 10 ms ticks independent of presentation |
| Display | Indexed FPGA returns and MCU car compositor | Native 320 × 240, at least 30 FPS per stage, p95 ≤ 30 ms, p99 ≤ 33.33 ms |
| CPU and SPI | 240 MHz and 60 MHz | Keep this tested profile and lower-speed options. The 60 MHz SPI setting exceeds the rating |
| FPGA | 1,633 of 2,304 LUT4s and all four block RAMs | Start with GPU 2.1 unchanged. Profile first |
| Package | 259,020 of 446,464 bytes | Keep at least 30 KiB free. Net growth budget 156,724 bytes |
| SRAM | 224 KiB total, shared with stacks and DMA | No new framebuffer, heap allocations or full-stage decompression. Check the link map and stack high-water marks on target |

The existing [physics](../../firmware/src/gpu/race.c) advances distance along a loop, smooths a sideways speed and clamps the car against fixed edges. [Track drawing](../../firmware/src/gpu/track.inc) assumes a single road interval per row. Both assumptions break on a switchback. Reuse the material pipeline, timing, controls, sound, replay interface and car artwork.

## 1. Prove the handling on a 600 m test stage

Build a host-testable vehicle module with no rendering or USB dependencies. The stage consists of a measured straight, constant-radius bend, downhill braking zone, gravel-to-grass transition, crest, tight hairpin and finish. Provide a reset point before each feature in the PC preview.

### Vehicle model

1. Keep position in world metres, heading, body-relative longitudinal and lateral velocity, yaw rate, four wheel speeds, engine speed, gear, steering rack position and suspension state. Road distance is a progress measurement. It must never force heading or speed.
2. Begin with a compact all-wheel-drive car. Configure mass, centre of gravity, yaw inertia, wheelbase, track widths, wheel radius, torque curve, gear ratios, brake bias and differential behaviour in data. Use the same tyre model for all cars.
3. Each tick, transform body velocity and yaw rate to wheel contact velocities. Sample ground height, slope, camber and surface separately under each wheel. Estimate normal loads from static weight, longitudinal and lateral transfer and suspension movement. Prevent negative loads and remove tyre forces from airborne wheels.
4. Compute longitudinal slip and slip angle in the wheel frame. Bound the low-speed denominator and blend to a stable standstill model. Give each surface a force curve with a peak and sliding tail. Limit combined cornering and braking forces by the available friction at each wheel. Integrate tyre torque back into wheel speed.
5. Apply engine torque through clutch, gearing and differentials. Include engine braking, a rev limiter, shift delay, aerodynamic drag, rolling resistance, gravity on slopes and handbrake torque at the rear wheels. Start with automatic shifting and a manual override.
6. Sum forces and yaw moments and integrate velocities before position. Substep the wheel solver if launch or lockup oscillates. Derive visual roll, pitch and wheel travel from loads. Add vertical body motion, crest unloading, flight and damped landing after flat-road behaviour passes.
7. Support spinouts, stopping across the road, driving backward and rejoining. Sweep the body footprint against barriers and solid props. Resolve glancing impacts differently from head-on hits. Add bounded damage to steering, power or tyres after collision response is repeatable.

This is a reduced rigid-body model with four tyre contacts. A full multibody suspension and deformable terrain are outside the initial hardware budget. Treat numerical grip and drivetrain parameters as provisional until validated.

### Controls on physical buttons

| Input | Proposed behaviour |
|---|---|
| LEFT / RIGHT | Progressive steering, fast reversal for countersteer, smooth return to centre |
| UP / DOWN | Progressive throttle and brake. Hold DOWN from standstill for reverse in automatic mode |
| PRM | Hold for handbrake. Move mute to Pause → Sound for the racer only |
| CH1 / CH2 | Shift down / up in manual mode. In Pause or Results, CH1 opens replay. In replay, CH2 changes camera |
| MOVE / SELECT | Driving camera / pace-note display |
| OK / AUTO / MENU | Start or pause / recover with time penalty / existing launcher exit |
| SAVE | Keep performance display |

PRM has a dedicated GPIO. Verify physical chords for braking, steering, shifting and handbrake before finalizing the layout. Use recorded key transitions to tune steering lock time, speed sensitivity and pedal ramps. Steering assistance, ABS and traction control should be explicit options. Default to automatic gears and mild input smoothing. Never steer toward the road automatically.

**Exit test.** Drive the test road in both directions. Compare acceleration, stopping distance, turning radius and yaw response on gravel and tarmac. Demonstrate power oversteer, lift-off rotation, countersteer recovery, locked wheels and split-grip braking. Reject instability, energy gain while coasting on level ground, and heading changes caused only by proximity to the road.

## 2. Replace the circuit format with point-to-point roads

Create a small offline stage compiler alongside [gpu_art.py](../../scripts/gpu_art.py). Author a spline centreline with elevation, changing width, crossfall, surface boundaries, shoulder profiles, roadside objects, checkpoints, recovery zones, notes and time splits. Compile deterministic, indexed chunks for direct reads from MCU flash. Store local offsets from chunk origins, quantize only after measuring reconstruction error and use denser samples around sharp turns and crests.

* **One source for graphics and physics.** Derive road edges, surface queries, collision primitives and note distances from the same sampled geometry. Require continuous boundaries between chunks. Reject foldovers, impossible widths, invalid gates and missing recovery positions in the compiler.
* **Progress and timing.** Use a local segment search with heading and continuity checks, plus ordered directional gates. A nearby return leg must not advance progress. Allow reverse motion while keeping checkpoint credit ordered. Interpolate the finish crossing within the physics tick. Include false starts, resets, shortcuts and penalties in the results.
* **Visibility.** Project road ribbons and terrain into camera space, clip against the near plane and depth-test visible spans. Support two visible sections on one scanline, a hidden road behind a crest, and the camera facing backward. Cull by chunk bounds and distance. Keep the existing fast span path on simple straights.
* **Roadside consequences.** Distinguish loose shoulders, grass, drainage ditches, snowbanks, breakable signs and solid trees or rocks. Prevent cuts with stage gates and physical geometry. AUTO returns the car to the last legal recovery point at rest with a visible penalty.

### Proposed replacement maps

| Current course | Original rally stage | Design target | Signature driving problem |
|---|---|---|---|
| Pine Park | **Pine Ridge** | 2.4 km of gravel forest | Crest into a tightening bend, muddy inside line, timber stacks and a narrow bridge |
| Red Mesa | **Copper Pass** | 3.0 km of mountain tarmac | Downhill hairpins, rock walls, exposed drops and a dusty braking zone |
| Night Run | **Frost Valley** | 2.6 km of snow and ice at dusk | Snowbanks, packed snow, icy shaded turns and a lit village finish |

These are proposed lengths. Prioritize a memorable sequence of corners over stretching a road to meet a distance. Start with Pine Ridge. Use the 600 m proving road as its first sector. Retain the old circuits as PC regression fixtures while migrating and leave them out of the final handheld rally package.

## 3. Rally presentation and event structure

* Replace lap and opponent indicators with elapsed stage time, split delta, current gear, speed and a distance-to-finish bar. Use one large upcoming pace note and a smaller following note. Avoid covering the exit of a corner.
* Generate an initial note list from curvature and elevation. Hand-edit hazards, tightening turns, crests, jumps, distances and “don't cut” calls. Use 1 for the slowest graded corner and 6 for the fastest, with distinct hairpin and square icons. Trigger calls by time to the feature, advance braking warnings for downhill or low grip, and suppress duplicate calls while reversing.
* Drive engine pitch from RPM and load. Add audible shifts, gravel spray, tyre scrub, impacts and landing sounds. Use distinct short cues to draw attention to notes. Leave spoken calls for a later flash and intelligibility test on the piezo.
* Reuse the three bodies. Tune the first as AWD, the second as a lighter FWD hatch and the third as a RWD coupe. Give the player meaningful differences in braking, traction, rotation and throttle response. Add rally wheels, raised ride height, mud flaps, number boards and stage-dependent dirt.
* Replace race kerbs and grandstands with ruts, gravel, forest edges, banks, rocks, roadside markers, snow and spectators outside the driving line. Limit dust, snow spray and headlight effects by measured row cost. Keep road edges and hazards legible in every quality mode.
* Offer chase, bonnet and low bumper views. Let the chase camera lag body yaw during a slide while following motion and keeping the road visible. Use authored trackside anchors for replay. Record world pose, orientation, wheel travel and speed so a spin or jump replays accurately.
* Offer practice, timed single stage and a three-stage rally with cumulative times, damage and limited repairs between stages. Start with session-only records per stage and car. Keep replay, best ghost and timing data separate. Pause freezes the simulation and timer.

## 4. Fit the handheld

| Proposed maximum net addition | Flash |
|---|---:|
| Vehicle solver, drivetrain, collisions | 30 KiB |
| Three compressed stage descriptions, gates and notes | 48 KiB |
| Terrain renderer, materials, props and car details | 42 KiB |
| HUD, sound, replay and event logic | 20 KiB |
| Total | 140 KiB |

These are allocation targets. Measure each increment against the actual ARC3 package. At 140 KiB net growth the package would have 44,084 bytes free. Do not spend the remaining margin until the largest stage and recovery tests pass.

* Measure the cost of a solo car with opponents removed before adding effects. Aim for at most 0.5 ms per physics tick at 240 MHz, including terrain queries. Log both average and worst tick time. A normal frame needs three or four ticks.
* Replace the distance-indexed 1,480 m ghost arrays with bounded, quantized samples and 32-bit stage timestamps. Budget a 300-sample, 16-byte replay ring at 4,800 bytes. Store the detailed ghost for the active stage and compact split records for the rest if the link map is tight. Keep synthetic benchmark records isolated.
* Reuse scene scratch space where lifetimes permit. Monitor stack, DMA buffers, audio underruns, row retries, quality transitions and worst frames. Reduce particles, distant foliage and reflection detail first. Keep tyre calculations, collisions, notes, timing and controls at full rate.
* Only consider new FPGA commands after profiling identifies a specific bottleneck. A candidate is a more compact sequence of depth-tested terrain spans. Require scalar parity, simulation, timing closure and an on-device A/B win before adopting it.

## 5. Delivery and validation order

| Milestone | Deliverable | Gate |
|---|---|---|
| 0 | Preserve GPU 2.1 working tree, package, logs and reference captures | Known recovery package and reproducible baseline |
| 1 | PC proving road, AWD physics and input telemetry | Repeatable handling tests and a recoverable slide on buttons |
| 2 | Handheld proving road using GPU 2.1, basic chase camera and split timer | Frame and tick budgets pass, no missed inputs or audio starvation |
| 3 | Complete Pine Ridge with pace notes, off-road collisions, recovery and replay | Full stage, reverse and shortcut tests, correct finish and penalties |
| 4 | Copper Pass and Frost Valley, FWD and RWD cars, terrain and camera polish | All nine stage/car combinations finish correctly, no false progress at switchbacks |
| 5 | Rally event, damage, service, sound and final optimization | Full event on the scope with captures, frame histograms and documented limits |

### Evidence for each build

1. Replay identical key traces at 20, 30, 45 and 60 FPS. Compare physics state at equal tick counts, finish time and checkpoint order. Test stationary steering, full lock, reverse, wheel lock, off-road rejoin, airborne landing, pause and recovery.
2. Record speed, RPM, yaw rate, wheel slip, normal loads, surface IDs, steering and throttle. Compare one parameter change at a time. Use measured vehicle data before making claims about real-world accuracy.
3. Extend the PC preview, ARM fixture and FPGA replay checks to crest, hairpin, split surface, dust, night and replay scenes. Verify row limits, clipped geometry, depth ordering, audio safety and memory bounds. Keep Beacon Isle and the USB updater in regression coverage.
4. On the scope, run an automated driver using only normal inputs. Measure each stage with sound and every camera separately. Record completed frames, p95/p99, worst frame, slowest full second, quality changes, physics backlog, USB faults and mixer underruns. Flag frames over 40 ms and reject sustained drops below 30 FPS at the default profile.
5. Finish with a human driving check. Can the driver judge grip, catch a slide, read two successive notes and finish a hairpin without fighting the controls? Use that feedback to tune the next build.
