# Arcade on the FNIRSI 2C53T

The `gamedev` branch runs a dedicated gaming guest on the AT32F403A and a custom scanline processor in the Gowin FPGA. It keeps both processors busy while sending a 320 × 240 RGB565 image to the ST7789V. The games run without a PC. Use USB for measurements, development updates and frame capture.

| Night Run | Beacon Isle |
| --- | --- |
| ![Night Run with the player in third place approaching a left bend](night.png) | ![Beacon Isle with two of five gems collected](gem.png) |
| Race three opponents over three laps. Brake for the tight bend after the tunnel. | Collect the five gold beacons. Dig out blocks and use them to build steps. |

These frames came from the FPGA via the SPI receive buffer on one 2C53T. The capture command checks each row against the software reference before sending it over USB. A capture reproduces the pixel data, without measuring the physical panel's scanout or tearing.

## Preview the current build

The player and all three opponents use a common projected mesh. In a turn you can see the side panels, wheels and rear wing change perspective. Night Run has illuminated towers and Red Mesa has layered rock formations. The road follows the existing projected cross sections and the far skyline remains procedural. Both courses have checkpoint gantries. Beacon Isle shades the ground around tall blocks, updates shadows after edits and draws sunlight on the ocean.

The racing frames and first island below are handheld captures. The alternate islands, launcher and cube illustrate the reference renderer. The translucent Time Trial ghost keeps its simpler silhouette. See [3D racing measurements](benchmark.md#3d-racing-at-60-mhz) for frame timing and test conditions.

| Checkpoint at dusk | Canyon bend |
| --- | --- |
| ![Night Run with a rival passing under the checkpoint](gantry.png) | ![Car turning past sandstone on Red Mesa](rocks.png) |

| Racing | Beacon Isle |
| --- | --- |
| ![Projected coupe in the illuminated tunnel](tunnel.png) | ![Gold beacon on the first island](island.png) |
| ![Red Mesa course with cacti and three rivals](mesa.png) | ![Snowy second island](snow.png) |
| ![Last lap at dusk](finish.png) | ![Volcanic third island at sunset](sunset.png) |

| Launcher | GPU demo |
| --- | --- |
| ![Game selector with SPI speed and battery](launcher.png) | ![Textured cube with vertex shading and translucent panels](shaded.png) |

On Windows with Visual Studio 2022 and the C++ desktop tools, run the following from the repository root. The first command performs a headless replay. The second opens the interactive preview. Neither accesses USB.

```bat
scripts\gpu_preview.cmd --verify
scripts\gpu_preview.cmd
```

The Windows preview starts muted. Press **M** to play the same procedural engine, tyre and island effects through the PC. Switch away from the window to silence playback. The headless check only evaluates samples in memory.

Press **1** for Night Run, **2** for Beacon Isle or **3** for the GPU demo. Press Left or Right before the countdown to choose the city or desert circuit. Press T to toggle Time Trial. Use the arrow keys to move. Space or Enter acts as OK, R as AUTO, A/D as strafe, Q/E as dig and build, and N as a new island. Esc exits. Press **P** to toggle the pilot or take over by pressing a driving control. During a race, compare full rows (F1), four rows out of five (F2), or half the rows (F3). The preview runs the firmware simulation, command encoder and pixel interpreter at 320 by 240. It does not emulate MCU or SPI timing.

## Reading the next turn

![Twin arrows point left with a bend ahead](advice.png) ![Red braking cue on a sharp right](braking.png)

Press **MOVE** in a race or **Q** in the preview to swap the speed bar for a turn guide. The arrows point into the next bend. The distance is in metres and the suggested speed is in km/h. The red cue estimates when to brake from your speed and the shape of the road. It leaves steering and braking to you. You can also switch the guide on the pause screen.

## Time Trial

![Time Trial selected on the Night Run starting grid](trialmenu.png) ![The driver's car trails a translucent lap ghost by 0.17 seconds](ghost.png)

At the starting grid, press **TRIGGER** to switch from the four-car race to a solo three-lap run. The first completed lap sets a target. A translucent cyan car follows your best lap when it's ahead and in view. A red positive split means you're behind. A green negative split means you're ahead. Press SAVE to switch between the split and frame rate.

Each course keeps its own best ghost until power-off or restart. The two replays and current lap use 6,676 bytes of RAM. Every two metres the game records the time and lateral position. A lap longer than 655.35 seconds still counts toward the finish but cannot replace the ghost. Arcade lap records stay separate.

## Building on Beacon Isle

![Build view showing a highlighted tile](aim.png) ![The same tile after digging one block](dug.png)

Press **AUTO** to pause, **OK** to switch between Scout and Build cameras, then **AUTO** to resume. Build looks down at the square 1.6 metres ahead. The number in the lower right shows its height. Dig with MOVE and place with SELECT. The top right shows how many blocks you carry. Both views use the same controls. Gold beacons are protected until collected.

## Playing

Both games show **LOW BAT** in the upper left when a filtered reading reaches 3.50 V or the raw low-voltage counter starts. It replaces the leftmost readout until charging starts or the reading reaches 3.60 V. The existing battery driver still controls when a game must stop and when the unit shuts down.

LEFT and RIGHT select a game. OK launches it. CH1 and CH2 are direct shortcuts. MENU leaves a game. POWER exits from the launcher. SELECT opens the display tests. PRM on the launcher cycles through SPI speeds. The star marks the experimental 60 MHz setting.

| Control | Night Run | Beacon Isle |
| --- | --- | --- |
| UP / DOWN | Throttle / brake | Forward / reverse |
| LEFT / RIGHT | Choose a course at the start or finish, steer during play | Turn |
| OK | Start, pause, resume or retry | Jump, change camera while paused or replay after finishing |
| AUTO | Return to the road | Pause or resume |
| CH1 / CH2 | | Strafe |
| MOVE / SELECT | Turn guide / cycle scene detail | Dig / place ahead |
| TRIGGER | Switch between Arcade Race and Time Trial at the grid or results | Generate a new island |
| PRM | Mute or unmute | Mute or unmute |
| SAVE | Toggle transfer rate and quality | Toggle transfer rate and quality |

Night Run and Red Mesa have separate session records. Each island has its own layout, starting terrain and five collectible beacons. The small cyan number next to the timer identifies the island modulo 1,000. The arrow shows the direction you face on the map. Finish an island and press OK to retry for a better time. TRIGGER generates a new island and clears the previous best.

Racing uses engine, tyre and impact effects. Beacon Isle plays short cues when you jump, dig, place a block, collect a beacon or finish an island. The mute setting follows you between games. Automated benchmarks stay silent.

Press SELECT to cycle through Native, 4/5 Rows and Half Rows. The grid and pause screen show the current choice. The setting persists until restart. Only the scenery changes during racing. The HUD and menus always use all rows.

The optional rate display averages completed frames over at least half a second. Each of the three illuminated bars represents a quality step. The display replaces the race position or island timer until you press SAVE again.

Both games start at **60 MHz SPI** with the core at 240 MHz. This exceeds the SPI rating. Use PRM at the launcher to select 30 MHz (240 MHz core) or 48 MHz (192 MHz core) if you see artifacts or instability. An error on return from a game selects 30 MHz. The launcher returns to the 240 MHz core on exit from play. All game state is volatile. Rebooting loses the session best and island edits.

## Building

For games that need more than the standalone build's 120 KiB limit, use the [dedicated Arcade updater](arcade-updater.md). Its `arcade` target builds a 436 KiB-capacity package and a fixed RS3-based manager. The `gpu-image` instructions below reproduce the standalone GPU1 firmware.

The standard build uses the indexed FPGA. Race frames can mix indexed rows with RGB565 rows for effects like the translucent time-trial ghost. Beacon Isle keeps its compact RGB565 path. Set `INDEX_TEST=0` for both build steps to reproduce the RGB-only profile. This uses `firmware/build/gpu/` instead of `firmware/build/gpu-index/`. Pass that directory to the Python target checks when using the alternate build.

Use the repository's [FPGA toolchain](../../fpga/README.md), the stock-shaped configuration template, the board SDK and ARM GCC. The hardware builds used GCC 13 on Linux. Run from the repository root.

```sh
SANITIZE=1 bash scripts/test_gpu.sh
bash fpga/build_gpu.sh
make -C firmware -f gpu.mk -j8 gpu-image
```

The test script checks the upload parser, sound buffer, geometry, controls, race, island and 8,880 crowded scenes across both courses and 3,000 close formations. It then runs SPI tests and compares two cube frames, both courses and one island scene in Icarus Verilog. Add `REPLAY=1` for full reference replays at five display rates. Set `STRESS_POSES=100000` with `SANITIZE=1` to extend both the racing and island memory checks. The build simulates the transport and span core before place and route. The generated header contains a compressed nonzero byte stream followed by its bitmap in one member. The FPGA build checks the firmware loader against every bit of the final SSPI file. The MCU checks the CRC of the complete expanded wire image before shifting it into volatile FPGA configuration memory.

### Check the compiled renderer

With a built guest, a Linux host with fused multiply-add, Python with Unicorn 2.1.4 and the FPGA toolchain, run these commands from the repository root. No hardware connection is needed.

```sh
bash scripts/gpu_target.sh
python3 scripts/test_gpu_target.py
bash scripts/gpu_replay.sh --capture
```

The first command links a test entry point to symbols from the guest ELF and generates reference frames using native C. The second runs the ARM code in the firmware binary, compares state, commands and pixels, and saves the command stream in `firmware/build/gpu-index/target.capture`. The last drives both edges of the simulated SPI interface and checks the actual pixel response. Rerun all three after changes to the firmware. The test entry point and capture are host-only artifacts.

## Standalone GPU1 installation and recovery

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

Run `gpu_controls.py` from the fresh launcher with both games idle and the default 60 MHz profile selected. It launches each game, moves on the island, checks the camera and block inventory with sound muted, switches the race course and time trial, stops each game and checks the clock and running image after each return.

On a matching guest at the idle 240 MHz launcher, `python scripts/gpu_games.py SERIAL NEW_FOLDER` checks RAM and representative frames, then measures fourteen silent scenes. This test temporarily selects the 192 MHz core and 48 MHz SPI and switches back on success. Use `--speed 60` for the default game clock or `--speed 30` for the slower setting. Both keep the core at 240 MHz. On a failure the script stops at the failing stage. Check status and the clock before continuing. Device commands never retry an update.

To measure a full three-lap race, run `python scripts/gpu_pilot.py SERIAL night night.json --speed 30` from the launcher. Choose `mesa` for the other track or `--speed 48` for the 192 MHz core profile. Use a fresh filename and leave the controls untouched. The test records progress, finish statistics and frame intervals. Keep the USB session open until the clock and image checks finish.

Each `--br` step halves SPI from HCLK/4. Zero selects 60 MHz at boot and 48 MHz on the temporary 192 MHz profile. Read the [protocol and results](benchmark.md) for what the counters mean and what remains untested.
