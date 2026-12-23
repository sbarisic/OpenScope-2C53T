# Standalone Episode 1 guest for the 2C53T

The game replaces the running instrument application. Switching applications rewrites MCU flash. Save before switching and keep USB power connected through reset. The game uses a local copy of Episode 1 and runs without a host. Do not connect test leads while the game is active.

## Starting and playing

Press **MENU** on the title screen. Press **OK** to choose New Game, the first episode and a skill level. On a USB-only charge screen, hold POWER. A cold start verifies the entire game file before drawing the title.

| Keys | Function |
| --- | --- |
| UP / DOWN | Move forward / backward |
| LEFT / RIGHT | Turn |
| CH1 / CH2 | Strafe left / right |
| PRM | Fire |
| OK | Use a door or switch, confirm in menus |
| TRIGGER / SELECT | Cycle weapons |
| MOVE | Automap |
| AUTO | Toggle always run |
| MENU | Open the menu or go back |
| SAVE | Save to the single slot |
| POWER for three seconds | Power off |

Use **Load Game** to restore. Options has a detail toggle and separate music and sound effect volumes. Normal detail uses 320 × 200 with vertical scaling to 320 × 240. Low detail skips alternating wall columns and duplicates horizontal pixel pairs in the 3D view. The HUD stays full width. Three or more matrix keys can still be ambiguous.

## Build and prepare

Use the regular OpenScope GCC, CMSIS and FreeRTOS prerequisites on Linux or WSL. The engine is built separately. Install Git, a host C compiler, Python 3, pyserial and the Arm GNU tools including objdump. From the repository root run

```sh
make -C firmware guest-doom
python3 scripts/doom.py prepare /path/to/doom1.wad /path/to/episode1.wad
```

Preparation accepts the identified local four-episode source or the recognized 1.9 shareware layout. Only the supplied four-episode source has been exercised here. It selects the first nine maps, converts the linedefs and validates the resulting directory. Keep both WADs, flash backups and build outputs private and outside version control.

The build fetches C sources, headers and license files from [the pinned same-board port](https://github.com/maksidze/DOOM-2C53T/tree/71284e2d15ea0c5ef113d79b5f4ac27ecc07d3c6) under firmware/build/engine. See scripts/doom_engine.py for the exact transformations. Retain the engine's GPLv3 license, individual source notices and the separate MCUDoomWadUtil license by Nicola Wrachien. The converter compiles from source locally. No upstream game data or prebuilt converter is used.

## Install and switch

Use a device already running the OpenScope USB updater with 224 KiB SRAM and a verified running image in one cache slot. Disconnect probes and leads, close the PC monitor and use stable USB power. Replace SERIAL with the device's 12-digit USB serial. Run from the repository root.

```sh
python scripts/doom.py status --serial SERIAL
python scripts/doom.py install --serial SERIAL --image firmware/build/doom/guest-doom.bin --wad /path/to/episode1.wad --dry-run
python scripts/doom.py install --serial SERIAL --image firmware/build/doom/guest-doom.bin --wad /path/to/episode1.wad
python scripts/doom.py switch openscope --serial SERIAL
python scripts/doom.py switch doom --serial SERIAL
```

Install backs up all 16 MiB under ~/OpenScope-backups/SERIAL and checks the filesystem. It replaces the other cached image and reserves the hidden, read-only FAT12 file SCOPEE1.DAT. This reduces available screenshot space by 9.375 MiB. Never format, move or delete the file. Switching reads both cached applications, checks their CRCs, build stamps and RAM installers, and reinstalls the selected one without re-uploading game data.

**Maintenance** ends play immediately. This includes verify, a switch dry run from the game and interrupted installs. Use `python scripts/doom.py restart --serial SERIAL` to leave maintenance after checks. Hold SELECT during game boot to enter maintenance manually. If an install was interrupted before committing the game file, rerun install with the identical image and WAD. For interrupted FAT writes, `recover ORIGINAL --serial SERIAL` needs the original hashed backup in its serial-number directory and matching journal data. It finishes the allocation. It does not erase the game. If USB is unavailable, the factory IAP entry is MENU held through a recessed RESET with USB connected.

## Storage and validation

The game image must end at or below 0x08080000. The internal level cache runs from there to 0x080FF800 exclusive, before the startup settings page. The CPU build tries 30 MHz for game reads. The GPU build checks the entire WAD using the 60 MHz fast-read command and DMA, with 30 MHz polling as a fallback on checksum mismatch. `fast=1` reports accelerated reads and `dma=1` under `perf` identifies the DMA path. USB maintenance and all writes use the original clock. The external file spans 0x340000 through 0xC9FFFF. Its WAD ends before 0xC00000. Two alternating 256 KiB banks preserve one logical save, followed by the allocation journal, file manifest and preferences. CRC checks verify reads before file commit. The installer compares the fallback slot and unrelated regions against the pre-install snapshot.

The save reconstructs a game from compressed per-tick inputs and checks a player and simulation digest. It does not serialize the entire world. Restoring takes longer as a run grows. The limit is 32,252 command runs and one day of simulation. Overflow leaves the last committed save intact. Changing the engine or WAD can invalidate the save.

Use Unicorn and pyelftools for the linked ARM test. Level -2 verifies the PD11 address line, reset pin, controller commands and a full 320 × 240 frame on the emulated display bus. Level -1 checks the MENU and OK sequence. Level 0 exercises the title and benchmark. Levels 2–9 inject the matching starting map on replay to test each level independently. These fixtures do not test campaign exits.

```sh
python3 scripts/test_doom_arm.py firmware/build/doom/guest-doom.elf /path/to/episode1.wad -2 -1 0 1 2 3 4 5 6 7 8 9
cc -DSTORE_HOST -Ifirmware/src/doom -Ifirmware/tests/doom firmware/src/doom/store.c firmware/tests/doom/test_store.c -o /tmp/test-store
/tmp/test-store /path/to/original-spi.bin /path/to/episode1.wad
python scripts/doom.py panel --serial SERIAL
python scripts/doom.py benchmark --serial SERIAL
```

The panel command samples the ST7789V directly between frames. Expect PD11 in alternate function mode (B), PD6 driven (3), landscape orientation (A0), RGB565 (low three format bits equal 5) and changing scan lines. A frame counter alone cannot verify the LCD bus or visible output.

The optional USB benchmark starts only on an idle title. Each pass runs the same short E1M1 sequence with movement, turns and firing, bypasses the save log and returns to the title. It excludes the first 35 ticks from timing. Frame percentiles are milliseconds with 512 as the overflow bin. The late counter tracks audio service gaps over 1,920 samples (about 174 ms with the 2,048-sample ring), which is an indicator of scheduling pressure. Listening and extended play still require physical testing.

## FPGA guest

Use Linux or WSL with the project's patched FPGA toolchain from `fpga/setup.sh`, the ARM tools above and the liblz4 shared library. Set `FPGA_TOOLCHAIN` to an existing installation when it lives outside `fpga/.toolchain`. From the repository root run

```sh
make -C firmware guest-doom-gpu
cc -O2 -Wall -Werror -DDOOM_GPU -Ifirmware/src/doom -Ifpga/out/doom \
  firmware/tests/doom/gpu_test.c firmware/src/doom/gpu.c -o fpga/out/doom/host-test
fpga/out/doom/host-test
DOOM_TEST_PEER=gpu python3 scripts/test_doom_arm.py firmware/build/doom-gpu/guest-doom.elf /path/to/episode1.wad 1
DOOM_TEST_PEER=drop python3 scripts/test_doom_arm.py firmware/build/doom-gpu/guest-doom.elf /path/to/episode1.wad 1
```

The build simulates the wire interface, synthesizes the rasterizer, routes the verified SPI pads and packs a separate `fpga/out/doom/gpu.fs`. It converts ASCII bit lines into the board's wire order and verifies every compressed block. The board verifies the decompressed CRC before and during the volatile configuration. The regular `guest-doom` target remains MCU only.

The image is `firmware/build/doom-gpu/guest-doom.bin`. For an existing installation with Doom in A and OpenScope in B, confirm the serial number and both cached images first. Save before switching. Keep leads removed and maintain USB power during the update. Only use these commands with that verified slot layout.

```sh
python scripts/doom.py switch openscope --serial SERIAL
python scripts/cdc_flash.py --stream-serial SERIAL --slot a firmware/build/doom-gpu/guest-doom.bin
python scripts/doom.py status --serial SERIAL
python scripts/doom.py gpu --serial SERIAL --status
```

The update leaves the game file and saves in place. To roll back, switch to OpenScope and repeat the slot A update with the previous game image. Holding SELECT at game startup enters maintenance before the GPU loader. Keep the existing bootloader recovery path available.

### Rendering and transport

The MCU decides geometry, visibility and ordering. The GPU samples 128-byte columns, bounded opaque runs and 64 × 64 flats. The MCU clips before submission, skips transparent holes and handles translated and fuzz effects locally. It commits returned palette indices after validation. The next drawing call or a phase boundary drains the single outstanding transaction. Time between calls can include geometry and SPI2 reads. A transport fault retires the device until reboot and redraws uncommitted pixels from pinned inputs.

The synchronous rasterizer uses SCLK for memory access and a byte-sliced 32-bit accumulator. There is no separate raster clock or reply queue. SPI3 uses mode 3, MSB first. Output launches after the previous rising sample edge. A chip-select rising edge discards the current command. The first header reply bit is ignored. The MCU owns all cache validity and bounds. An interrupted or corrupt upload can touch FPGA RAM and must invalidate the session. A new boot rewrites the volatile configuration.

| Byte range | Contents |
| --- | --- |
| 0 | D0 identify, D1 texture upload, D2 map upload, D3 column or opaque post, D4 span |
| 1 | Rolling tag included in CRC |
| 2–3 | Upload byte address or light slot in bits 14–12 plus aligned column base |
| 4–7 | Initial fixed-point position |
| 8–11 | Modular step |
| 12–13 | Payload count, 1–494 bytes |
| 14 onward | Upload bytes on MOSI or returned pixels on MISO |
| Last four | Big-endian CRC-32/MPEG-2 of MOSI header followed by the active payload direction |

The 512-byte transaction cap includes header and checksum. All numeric fields use big-endian wire order. D0 returns A7 bytes. Each boot checks identity, full texture uploads, lighting, columns and spans before accepting a speed. The two texture blocks share 4 KiB between planes and columns. Eight light maps use another block. The FPGA has no access to the framebuffer, external flash or LCD.

The scheduler estimates local drawing and bus cost by class and output length. At 60 MHz it can sample one qualifying draw per class early in play. These startup samples are counted as pilots and may include a cold upload. Subsequent choices charge cache misses, credit bounded overlap, prefer the accelerator near a tie and cap projected extra time at 0.25 ms per frame. A frame can run entirely on the MCU. The renderer puts the hot loops and geometry tables in the AT32 fast region below `0x08020000`. The plane scratch buffer becomes a pair of line buffers only after all drawing is complete.

### Measurement

Run each check separately from the idle title. The default busy route walks, turns and fires. The quiet route turns in place. Each run restores the saved volume and detail values. The client restores automatic selection after a diagnostic run.

```sh
python scripts/doom.py gpu --serial SERIAL
python scripts/doom.py gpu --serial SERIAL --route quiet
python scripts/doom.py gpu --serial SERIAL --music
python scripts/doom.py gpu --serial SERIAL --detail low
python scripts/doom.py gpu --serial SERIAL --mode cpu
python scripts/doom.py gpu --serial SERIAL --mode check
```

Check mode submits every supported draw and compares each pixel against an independent scalar calculation before committing. Its FPS includes that extra work. GPU counters cover the whole route, including warm-up. Phase and WAD counters start at the first qualifying presentation. Phase totals use 240 MHz cycles and exclude synchronous flash setup and wait cycles reported separately under `cycles`. The LCD counter ends at the final submitted row's DMA completion. The frame count measures completed gameplay writes on distinct simulation tics. Panel scanout, perceived tearing and sound quality require separate observation.
