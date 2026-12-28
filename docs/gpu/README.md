# Arcade on the FNIRSI 2C53T

The `gamedev` branch runs a dedicated gaming guest on the AT32F403A and a custom scanline processor in the Gowin FPGA. It keeps both processors busy while sending a 320 × 240 RGB565 image to the ST7789V. The games run without a PC. Use USB for measurements, development updates and frame capture.

| Ridge Run | Palm Quay |
| --- | --- |
| ![Gravel stage using the chase camera](gpu22/pine.png) | ![Palm Quay in the software renderer](quay/drive.png) |
| Start in practice or compete against the clock on three rally stages. | Take delivery jobs, swap cars and explore the coast. |

Palm Quay images here show the 320 × 240 software renderer. For handheld captures, the 2C53T checks each FPGA row against the software reference, draws the car and instruments on the MCU and sends the completed image over USB. This verifies pixels but cannot measure physical panel tearing.

## Preview the current build

Ridge Run replaces the three circuit races in the managed Arcade package. The old circuits are still available as development fixtures. See [GPU 2.2 measurements and captures](gpu-2.2-results.md), [the original rally measurements](rally-results.md) and [the previous GPU 2.1 racer](gpu-2.1-results.md).

| Copper Pass | Frost Valley |
| --- | --- |
| ![Tarmac from the cockpit](gpu22/cockpit.png) | ![Frost Valley start](gpu22/snow.png) |

On Windows with Visual Studio 2022 and the C++ desktop tools, run the following from the repository root. The first command performs a headless replay. The second opens the interactive preview. Neither accesses USB.

```bat
scripts\gpu_preview.cmd --verify
scripts\gpu_preview.cmd
```

The Windows preview starts muted. Press **M** to play the same procedural engine and tyre effects through the PC. Switch away from the window to silence playback. The headless check only evaluates samples in memory.

Press **1** for Ridge Run, **2** for Palm Quay or **3** for the GPU demo. Press **P** to toggle the pilot. Use arrows to drive, Space or Enter for OK and Esc to exit. Press T to select the event, H for handbrake, C for MOVE, V for SELECT, A and D for CH1 and CH2, and R for recovery. In Palm Quay, Q enters or leaves a car, E takes a job or switches weapons on foot, N toggles the map, A slides or fires, and D sprints on foot.

F1–F3 compare native, four-fifths and half rows in the preview. F4–F9 reset to six practice points at 0, 95, 205, 272, 385 and 535 metres. The preview runs the game code and pixel interpreter on the PC. Measure frame rate and SPI timing on the handheld.

### Rally materials

| Pine Ridge | Frost Valley |
| --- | --- |
| ![Gravel and pine forest](gpu22/material-gravel.png) | ![Icy road and snow-laden trees](gpu22/material-ice.png) |

These are 320 × 240 host renders of presets 2 and 18. The [art generator](../../scripts/gpu_art.py) builds the road, verge, cutouts and smaller versions of each road texture. The [renderer](../../firmware/src/gpu/rally_view.inc) repeats the 32-texel road tile five times across the lane and switches to filtered 16- and 8-texel versions in the distance. Tracks and wet patches share the surface coordinates. Bridge planks and marshals occupy spare space alongside the smaller textures, keeping each stage at four texture pages and 18 upload packets.

### Rally lettering

The HUD blends 4-bit glyph coverage into the current RGB565 scanline after palette expansion. The timer, speed and gear use fixed-width digits. Other lettering uses variable spacing at 10 and 15 pixels high. The cockpit and car badge use 6-pixel glyphs and the countdown uses 35-pixel numerals.

The [coverage tables](../../firmware/src/gpu/hud_font.h) are checked in, so normal builds need no font tools. To regenerate them, run [gpu_hud_font.py](../../scripts/gpu_hud_font.py) with Pillow and the path to DejaVuSans-Bold.ttf. The [font license](../../firmware/src/fonts/LICENSE-DejaVu.txt) applies.

## Driving Ridge Run

Press CH1 at the launcher. **TRIGGER** cycles through Time Trial, Rally and Practice. Use LEFT or RIGHT for a stage in Time Trial and UP or DOWN for a car. MOVE switches between automatic and manual gears. The silver-grey **WMB 60E** starts selected. It drives the rear wheels. The Kite drives all four and the Finch drives the front wheels. Changing cars rotates the preview so you can see both sides.

While driving, **MOVE** cycles through chase, bonnet, bumper and cockpit views. Press it three times from chase to see the wheel, speed, gear and tachometer. On Copper Pass the wipers sweep the windscreen. On Frost Valley look for the headlight pool on snow.

* **Practice** covers the first 600 m of Pine Ridge. Try braking in a straight line, then turn into the hairpin and tap PRM to loosen the rear. Steer against the slide and release the handbrake before accelerating.
* **Time Trial** runs one stage. The first run sets the benchmark. A green split means ahead, red means behind. Each stage remembers a best time for each car and one coarse ghost for the last record-setting car. Timing data lasts until reboot.
* **Rally** runs all three stages in order. Damage carries forward. Press UP between stages to use one of two service actions, repairing up to 40 damage points per action. OK advances and TRIGGER abandons the event.

Wait for the three counts or press OK again to skip them. Accelerating too early adds three seconds. Hold DOWN after stopping to reverse in automatic. In manual, shift below first at rest and use UP for power. Press CH2 near rest to shift back to first.

The large note shows direction, severity and metres to the call. A 1 is tight, a 6 is fast and HP means hairpin. The smaller note previews the next feature. A short tone draws attention to a call. SELECT toggles notes. Cross each 100 m gate in order. Return to a missed gate or use AUTO to recover near the previous one.

Pause with OK. UP toggles ABS, DOWN toggles traction control, RIGHT changes steering between speed-sensitive and direct, MOVE changes transmission, SELECT toggles the ghost and PRM toggles sound. TRIGGER returns to selection. CH1 opens the last 15 seconds of replay. CH2 swaps trackside and chase views. CH1 or OK returns to the previous screen. In automatic you can also enter replay while driving.

### Drifting the WMB 60E

| Pause control in the PC preview | Countersteering on gravel in the PC preview |
| --- | --- |
| ![Drift on and traction control off](gpu22/drift-pause.png) | ![Angle bar during a ten-degree slide](gpu22/drift-gravel.png) |

Select the WMB 60E, start the stage and pause with OK. Press **LEFT** to enable **Drift**, then OK to resume. LEFT in Pause toggles it back off and restores your previous traction control choice. DOWN in Pause turns traction control on and exits Drift. Choosing another car clears Drift. The Kite and Finch keep their normal controls.

Try the gravel practice stage at about 50 km/h. Hold UP and steer into a bend, then tap the opposite direction as the rear swings out. Feather UP to maintain the slide or release it to bring the rear tyres back into grip. A short tap of PRM can start the slide on higher-grip surfaces. The chase camera follows the direction of travel partway so you can see the angle of the car.

The horizontal bar measures signed sideslip. The angle appears after 0.1 seconds of sustained rear slip above 5 m/s. Straight wheelspin, impacts and airborne time do not qualify. Drift uses a simulated limited-slip rear differential, slower throttle response and quicker countersteering. The automatic gearbox checks road speed before upshifting under wheelspin. These are game tuning choices.

## Exploring Palm Quay

Press **CH2** or choose **Palm Quay** at the launcher. You start in a silver sedan on the waterfront grid. Stop beside a parked car, press **MOVE** to get out, walk up to the other car and press **MOVE** again. Nine cars are available across 36 blocks. The traffic moves independently. The chase camera uses a lightweight 10–12 panel car body. On foot, the shoulder camera follows an articulated character with a distance-based stride, moving arms, a weapon stance and recoil. The handheld and interactive preview render the background at 320 × 120, then composite the player and instruments at 320 × 240. The waterfront has sailboats, street lamps, café umbrellas and 84 moving pedestrians.

| Driving | Walking |
| --- | --- |
| ![Palm Quay from behind the sedan](quay/waterfront.png) | ![Out of the car on the boulevard](quay/walk.png) |

| Uptown delivery | On foot during a pursuit |
| --- | --- |
| ![Current objectives at top left](quay/job.png) | ![Over-shoulder view with ammo, health and a responding patrol](quay/action.png) |

* Press **SELECT** in a car to take a 45-second delivery. Follow the gold marker. Reach it in a car to collect 100 plus a time bonus. Each successful job advances to the next of six destinations. If you run out of time, press SELECT to try again.
* The minimap faces north. Mint shows your position and direction. **TRIGGER** opens the full map with white dots for parked cars. The map and pause screens freeze the delivery timer.
* On foot, turn toward a visible target and watch the crosshair turn gold. Hold CH1 to fire. SELECT switches between a 10-round pistol and a 24-round SMG. Empty magazines reload automatically. A shot startles nearby pedestrians. A hit makes a pedestrian fall and temporarily takes them out of play.
* A hard collision or firing a weapon attracts a patrol. Keep more than 45 metres away for 3.5 seconds or let the pursuit timer expire. A hit raises the alert to two diamonds. Officers can leave their vehicle and fire back. Shooting an officer raises the alert to three diamonds and can bring reinforcements. Getting caught or losing all health costs up to 100 and cancels the delivery. Health regenerates once pursuit ends.
* The upper left lists your objective, distance and remaining time. Cash and speed sit at the bottom of the full-height view. On foot, weapon, ammunition and health replace the speed display. **OK** pauses and shows controls.

### Palm Quay on the 2C53T

These are short tests on one handheld at 240 MHz core and 60 MHz SPI. Firmware CRC `fb3f23b8` was verified after the restart. Each automated route ran for seven seconds. The timing counters measure completed frame transfers and exclude panel scanout.

| Scene | Previous full-row FPS | Paired background FPS | Worst paired frame |
| --- | ---: | ---: | ---: |
| Delivery | 20.13 | 34.37 | 30.17 ms |
| Sprint | 19.12 | 32.82 | 31.27 ms |
| Pursuit on foot with gunfire | 19.38 | 33.80 | 31.11 ms |
| Patrol chase by car | 19.53 | 33.04 | 31.64 ms |
| Waterfront | 17.47 | 35.20 | 30.11 ms |

Three additional runs used USB button events with sound enabled. Driving averaged 33.19 FPS, sprinting 32.79 FPS and firing the SMG 32.84 FPS. The last run registered 32 shots, a three-diamond alert and a deployed officer. Across the eight runs, all 1,718 frames finished within 40 ms. The longest took 32.39 ms. All eight finished at the highest scene quality. These results cover about 51 seconds of gameplay.

## Playing

Both games show **LOW BAT** at the top when a filtered reading reaches 3.50 V or the raw low-voltage counter starts. It stays visible until charging starts or the reading reaches 3.60 V. The existing battery driver still controls when a game must stop and when the unit shuts down.

LEFT and RIGHT select a game. OK launches it. CH1 and CH2 are direct shortcuts. MENU leaves a game. POWER exits from the launcher. SELECT opens the display tests. PRM on the launcher cycles through SPI speeds. The star marks the experimental 60 MHz setting.

| Control | Ridge Run | Palm Quay |
| --- | --- | --- |
| UP / DOWN | Select car on the grid, throttle / brake on the road | Forward / reverse |
| LEFT / RIGHT | Choose a stage in Time Trial, steer during play | Turn |
| OK | Start, skip countdown, pause, resume or retry | Pause or resume |
| AUTO | Return to the road | Return to an intersection |
| CH1 / CH2 | Manual downshift / upshift, replay in Pause or Results | Slide in car or fire on foot / sprint on foot |
| MOVE / SELECT | Cycle driving camera / toggle notes | Enter or exit car / take job or switch weapon on foot |
| TRIGGER | Choose event at the start | Toggle map |
| PRM | Handbrake, or mute while paused | Mute or unmute |
| SAVE | Toggle FPS | Toggle FPS |

Both games use procedural engine sounds. Palm Quay switches to short gunshot effects on foot and silences sound during pause and map use. The mute setting follows you between games. Scene tests stay silent.

Both games start at **60 MHz SPI** with the core at 240 MHz. This exceeds the SPI rating. Use PRM at the launcher to select 30 MHz (240 MHz core) or 48 MHz (192 MHz core) if you see artifacts or instability. An error on return from a game selects 30 MHz. The launcher returns to the 240 MHz core on exit from play. All game state is volatile. Rebooting loses the session best and city progress.

## Building

GPU 2.2 uses the [dedicated Arcade updater](arcade-updater.md). The 120 KiB standalone build is too small. Use the managed package for ongoing updates. First-time provisioning also requires a manager and separate recovery checks. See [assets and rebuild steps](../../assets/racer/README.md).

Use the repository's [FPGA toolchain](../../fpga/README.md), the stock-shaped configuration template, the board SDK and ARM GCC. The hardware builds used GCC 13 on Linux. Run from the repository root.

```sh
SANITIZE=1 bash scripts/test_gpu.sh
bash fpga/build_gpu.sh
make -C firmware -f gpu.mk -j8 MANAGED=1 build/arcade/arcade.arc3
```

The test script checks the rally physics, timing, packet bounds and replays, alongside the update, audio, Palm Quay and legacy island tests. The legacy circuit fixtures exercise 13,320 crowded scenes and 3,000 close formations. It then runs SPI tests and compares two cube frames, all three courses and one island scene in Icarus Verilog. Add `REPLAY=1` for full circuit replays at five display rates. For the rally use the Windows preview verification command above. Set `STRESS_POSES=100000` with `SANITIZE=1` to extend both the racing and island memory checks. The build simulates the transport and span core before place and route. The generated header contains a compressed nonzero byte stream followed by its bitmap in one member. The FPGA build checks the firmware loader against every bit of the final SSPI file. The MCU checks the CRC of the complete expanded wire image before shifting it into volatile FPGA configuration memory.

### Check the compiled renderer

With a built guest, a Linux host with fused multiply-add, Python with Unicorn 2.1.4 and the FPGA toolchain, run these commands from the repository root. No hardware connection is needed.

```sh
MANAGED=1 bash scripts/gpu_target.sh
python3 scripts/test_gpu_target.py firmware/build/arcade
bash scripts/gpu_replay.sh --capture firmware/build/arcade/target.capture
```

The first command links a test entry point to symbols from the guest ELF and generates reference frames using native C. The second runs the ARM code in the firmware binary, compares state, commands and pixels, and saves the command stream in `firmware/build/arcade/target.capture`. The last drives both edges of the simulated SPI interface and checks the actual pixel response. Rerun all three after changes to the firmware. The test entry point and capture are host-only artifacts.

## Standalone GPU1 installation and recovery

Historical reference for the older standalone branch state only. Use [ARC3](arcade-updater.md) for GPU 2.0.

**This replaces the bootable instrument application.** Use a backed-up 2C53T with 224 KiB SRAM, the original factory updater, stable USB power and all leads removed. Keep access to MENU and RESET. The GPU guest cannot operate as an instrument. The instructions below describe the tested development layout. They do not cover a HID bootloader, Doom or a different device.

1. With RS3 OpenScope in Meter and GEN off, close the monitor and save a fresh backup using the exact matching RS3 package directory. The capture directory must be new.

   ```sh
   python scripts/gpu_recovery.py /private/unit-backup /private/matched-rs3-pack --capture SERIAL
   ```

2. Check both GOOD generations, active package hashes, internal flash, settings, calibration, journals and both preset tails. Save the private backup and SHA256SUMS outside Git. Keep the 495,616-byte `APP_2C53T_RS3_RETURN.bin` from this unit. The loader overwrites the start of OpenScope. A bootstrap alone may leave a gap there.
3. For the initial installation, enter Firmware Upgrade with MENU held through a recessed RESET. Verify the USB identity and the IAP volume. Use a single sequential copy of `firmware/build/gpu-index/guest-gpu.bin` as `APP_2C53T_GPU.bin`. The [factory updater](../../reverse_engineering/analysis_v120/factory_iap_bootloader_usb_update_path_2026-11-20.md) consumes writes in arrival order. Never copy a full flash dump, an FPGA file or incidental files onto this volume.
4. To return to RS3, use the same factory procedure with the per-unit return file alone. After boot, capture again and compare both caches, the upper bank, settings and calibration with the originals. Check OpenScope, SDR and CAN switching. The offline erase model covered all 242 pages. The hardware restore rehearsal was skipped at the owner's request. A full restore from the gaming guest remains unverified.

The linker and host check enforce `0x08007000..0x0807ffff`. The factory handles its own update flag immediately below the guest. The GPU updater has a tighter 120 KiB staging limit. It does not use either W25Q cache or the upper flash bank.

### Offline update checks

Use Python with pyserial for the backup rehearsal and Unicorn 2.1.4 for the ARM instruction test. Neither test opens the device. Replace BACKUP with a private RS3 backup directory or omit `--replay BACKUP` for generated test data.

```sh
python scripts/test_gpu_backup.py --replay BACKUP
python scripts/test_gpu_installer.py firmware/build/gpu-index/guest-gpu.bin
make -C firmware -f gpu.mk gpu-cdc-test
python scripts/test_gpu_target.py --cdc
```

The installer test runs the compiled SRAM routine against a flash model. It checks the accepted size boundaries, page transitions, flash errors and final stack pointer write. The model cannot test power integrity, real flash latency or factory recovery on the board. The last two commands build and run a test fixture for the compiled USB CDC driver. Like the graphics test, they use a test-only trampoline outside the guest image.

### Subsequent standalone GPU1 updates

Install pyserial and replace SERIAL with the unit's USB serial. Use a trusted USB host. Return to the launcher first. Keep the matching `.elf.symbols` and `.elf.ram` files beside the binary. The default updater invocation checks the installer disassembly, ELF symbol list and image, transfers the complete image into SRAM and cancels. Adding `--install` explicitly requests programming.

```sh
python scripts/gpu_bench.py SERIAL status
python scripts/gpu_update.py SERIAL firmware/build/gpu-index/guest-gpu.bin
python scripts/gpu_update.py SERIAL firmware/build/gpu-index/guest-gpu.bin --install
```

The guest checks target marker, byte count, ordered offsets, vectors, power, idle DMA and CRC. It disables interrupts, runs the page installer from SRAM, verifies each halfword, publishes the initial stack pointer last and resets. The host verifies image length and CRC from running flash. CRC detects corruption and provides no authentication. A power cut during programming requires factory recovery. A dropped response to an apply command is ambiguous. Check the running build before retrying.

## Developer tools

```sh
python scripts/gpu_controls.py SERIAL
python scripts/gpu_bench.py SERIAL ram --br 1 --pat 6 --out trials.jsonl
python scripts/gpu_qualify.py SERIAL trials.jsonl --path direct --br 1
python scripts/gpu_bench.py SERIAL race --br 1 --pat 2 --seconds 10 --out trials.jsonl
python scripts/gpu_capture.py SERIAL racecheck 3 night.png
python scripts/gpu_capture.py SERIAL compare 4 cube.raw
ffmpeg -f rawvideo -pixel_format rgb565le -video_size 320x240 -i cube.raw -frames:v 1 cube.png
```

Use a fresh filename for each capture. A `.png` suffix saves a viewable image. Other names receive 153,600 bytes of little-endian RGB565. The reported CRC always covers the unconverted pixels. The `compare` presets 0 through 7 select different cube angles. Captures freeze the requested preset before sending the image header so that host latency cannot advance the game.

Run `python scripts/test_gpu_host.py` to test the console helpers with a fake device. For the bit-level SPI simulation, use `bash scripts/gpu_replay.sh` with Verilator. Pass `1` for every simulation tick. The full test can take tens of minutes.

Run `gpu_controls.py` from the fresh launcher with both games idle and the default 60 MHz profile selected. It launches each game, checks entering and leaving a car, accepting a job and toggling the map on city builds, switches the race course, time trial and replay cameras, stops each game and checks the clock and running image after each return.

On a matching guest at the idle 240 MHz launcher, `python scripts/gpu_games.py SERIAL NEW_FOLDER` checks RAM and representative frames, then measures eighteen silent scenes on GPU 2.1, including both replay views. Palm Quay builds use the boulevard and waterfront for the two city trials. GPU 2.0 runs the original fourteen scenes. This test temporarily selects the 192 MHz core and 48 MHz SPI and switches back on success. Use `--speed 60` for the default game clock or `--speed 30` for the slower setting. Both keep the core at 240 MHz. On a failure the script stops at the failing stage. Check status and the clock before continuing. Device commands never retry an update.

Run `python scripts/gpu_drive.py SERIAL runs.jsonl 0 1 4 6 7 8 9` from the idle launcher for all stages followed by practice in each camera. Use a fresh filename and keep USB connected. The [protocol](protocol.md) lists alternate car runs. For a silent test use `python scripts/gpu_pilot.py SERIAL pine pine.json --speed 30` or choose `copper`.

Each `--br` step halves SPI from HCLK/4. Zero selects 60 MHz at boot and 48 MHz on the temporary 192 MHz profile. Read the [protocol and results](benchmark.md) for what the counters mean and what remains untested.
