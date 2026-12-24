# Doom on the FNIRSI 2C53T

The **`doom` branch** turns the 2C53T oscilloscope into a standalone handheld for Doom Episode 1. Play all nine maps with the front-panel buttons, hear music and sound effects through the piezo buzzer, and save your game to the scope’s flash. Once installed, you can unplug USB and play on battery power.

<p align="center">
  <a href="docs/images/doom/menu.png"><img src="docs/images/doom/menu.png" width="42%" alt="Doom’s main menu open over a level on the FNIRSI 2C53T"></a>
  <a href="docs/images/doom/gameplay.png"><img src="docs/images/doom/gameplay.png" width="52%" alt="First-person gameplay on the 2C53T with the pistol and status bar visible"></a>
</p>

[Controls](#controls) · [Installation](#installation) · [Switching back to OpenScope](#switching-back-to-openscope) · [Architecture](#architecture) · [Performance](#performance)

> [!IMPORTANT]
> Doom replaces the running instrument firmware. **Disconnect all probes and test leads** before installing or playing. To use the scope or multimeter again, switch back to OpenScope. For the instrument firmware itself, see [OpenScope 2C53T](https://github.com/DavidClawson/OpenScope-2C53T).

## Controls

At the title screen, press **MENU**, then **OK** to choose **New Game**. Select the first episode and a difficulty. If the USB charging screen appears, hold **POWER** to start.

| Button | Action |
| --- | --- |
| ↑ / ↓ | Move forward / backward |
| ← / → | Turn left / right |
| **CH1** / **CH2** | Strafe left / right |
| **PRM** | Fire |
| **OK** | Open a door, operate a switch or confirm a menu choice |
| **TRIGGER** / **SELECT** | Cycle weapons |
| **MOVE** | Toggle the automap |
| **AUTO** | Toggle always run |
| **MENU** | Open the menu or go back |
| **SAVE** | Write the single quick-save slot |
| **POWER** (hold three seconds) | Power off |

Choose **Load Game** to resume. The save records your inputs and replays them to reconstruct the game, so longer runs take longer to load. Some combinations of three or more buttons can be ambiguous on the keypad.

**Options** has independent music and effects volumes and a detail toggle. Full detail renders at 320 × 200 and scales vertically to the 320 × 240 LCD. Low detail draws pairs of horizontal pixels in the 3D view and keeps the HUD at full resolution.

## Installation

### Before you start

- **Stock firmware?** Start with the [factory calibration backup](docs/install.md#back-up-your-factory-calibration-first) and [OpenScope installation guide](docs/install.md). The Doom installer requires an [OpenScope build with USB updates](docs/design/ch1_streaming.md#subsequent-usb-updates), 224 KiB of SRAM and exactly one intact firmware slot matching the running build.
- **Already have Doom installed?** Skip the first-time installer. You can [switch applications](#switching-back-to-openscope) without uploading the game again. To update Doom in slot A with OpenScope in B, follow the [slot update procedure](docs/design/doom.md#fpga-guest). For the **link** build, substitute `firmware/build/doom-link/guest-doom.bin` for the older `doom-gpu` image in that example. Only the link build reads packed DLK2 files.
- **Bring your own game data.** The [converter](scripts/doom_wad.py) recognizes the Doom 1.9 shareware `DOOM1.WAD` and one specific four-episode IWAD. The four-episode file was used for the hardware tests. Only Episode 1 is installed. No WAD is included.

### 1. Build the firmware and prepare Episode 1

Use Linux or WSL. Follow the [build prerequisites](docs/building.md#prerequisites) for the Arm GNU tools, AT32 library and FreeRTOS. You also need Git, Make, host GCC, Python 3, pyserial and the LZ4 shared library. The [FPGA setup script](fpga/setup.sh) lists its additional packages. Run the commands from the repository root.

```sh
# One-time FPGA toolchain setup. Skip if already installed.
bash fpga/setup.sh

make -C firmware guest-doom-link
python3 scripts/doom.py prepare /path/to/DOOM1.WAD ../episode1.wad
```

The build fetches the pinned engine sources, simulates and builds the FPGA designs, and produces `firmware/build/doom-link/guest-doom.bin`. The converter writes a new file and refuses to overwrite an existing one. Keep your original IWAD, converted files and device backups outside the repository.

For an MCU-only build, use `make -C firmware guest-doom` and substitute `firmware/build/doom/guest-doom.bin` below. Skip FPGA setup and the optional packing step.

### 2. Check the device and install

Close the PC monitor, exit Streaming or CAN Monitor, and connect the powered scope by USB. Run the installer on the computer that can access the USB serial port. Replace `SERIAL` with the scope’s 12-character hexadecimal USB serial number. On Windows, use `python` if that is your Python 3 launcher.

```sh
python3 -m serial.tools.list_ports -v
python3 scripts/doom.py status --serial SERIAL
python3 scripts/doom.py install --serial SERIAL --image firmware/build/doom-link/guest-doom.bin --wad ../episode1.wad --dry-run
```

The dry run backs up all 16 MiB of external flash under `~/OpenScope-backups/SERIAL/` and reports which firmware slot will be replaced. Check that the retained slot contains your working OpenScope build.

> [!WARNING]
> Installation replaces the other cached firmware image and reserves **9.375 MiB** of screenshot storage in the hidden file `SCOPEE1.DAT`. Keep that file in place. Do not format the drive. Maintain stable USB power through installation, verification and restart.

```sh
python3 scripts/doom.py install --serial SERIAL --image firmware/build/doom-link/guest-doom.bin --wad ../episode1.wad
```

Wait for verification and the Doom title screen. A cold boot checks the game file before displaying the title.

### 3. Optional fast game package

Once the **link** build boots with the prepared WAD, you can migrate to DLK2. The package keeps compressed blocks alongside direct copies of frequently read sprites and walls. It uses more space than the prepared WAD but lets the MCU fetch a texture column in one transfer.

```sh
python3 scripts/doom_pack_game.py ../episode1.wad ../episode1.dlk
python3 scripts/doom.py migrate --serial SERIAL ../episode1.dlk
```

Migration verifies that both files represent the same game and checks the protected flash regions, including saves. Keep the backup until verification finishes. Before downgrading to a guest without DLK2 support, use the link build to [migrate back to the prepared WAD](docs/design/doom.md#preparing-and-migrating-the-game).

## Switching back to OpenScope

Save first. Each switch rewrites MCU flash from a cached image and restarts the scope. Leave USB power connected. You only need the command for the application you want to start.

| Destination | Command |
| --- | --- |
| OpenScope | `python3 scripts/doom.py switch openscope --serial SERIAL` |
| Doom | `python3 scripts/doom.py switch doom --serial SERIAL` |

If a transfer is interrupted, keep the backup and follow the [recovery instructions](docs/design/doom.md#install-and-switch). Hold **SELECT** during Doom startup to enter maintenance. If the application will not boot, keep USB connected, hold **MENU** and press the recessed **RESET** button to enter the factory updater.

## Architecture

![Data flow between the AT32F403A, external flash, Gowin FPGA, LCD and piezo buzzer](docs/images/doom/architecture.png)

The **240 MHz AT32F403A** runs the game at 35 simulation ticks per second. It determines what is visible, clips geometry and decides whether each draw is faster locally or on the FPGA. Both paths write to one 64,000-byte indexed framebuffer in MCU RAM.

- **Graphics.** The Gowin FPGA samples textures and applies lighting to walls, floors, ceilings and sprites. Over full-duplex SPI3, the MCU can send a new command while receiving the previous result. It checks the reply before committing pixels. If a transfer fails, the MCU redraws the pending work locally. The FPGA starts at 100 MHz with a 25 MHz fallback.
- **Display.** The MCU converts palette indices to RGB565 in alternating row buffers. DMA sends the rows to the LCD over the 16-bit parallel bus.
- **Audio.** The shared mixer combines OPL2 music with up to eight sound effects, applies EQ and soft saturation, and fills a 2,048-sample ring buffer. A timer feeds the piezo at 11,025 samples per second.

## Performance

On one 2C53T, the packed game reached **34.55 FPS** on a busy stretch of E1M1 at full detail. Each run measured about six seconds with sound effects enabled. These benchmarks predate the latest mixer change.

| Route | Renderer | Music | FPS |
| --- | --- | --- | ---: |
| Busy | Automatic | Off | **34.55** |
| Busy | MCU only | Off | 34.55 |
| Busy | Automatic | On | 33.90 |
| Quiet | Automatic | Off | 35.06 |

With automatic rendering and music off, the busy run took 29 ms per frame at the median and 36 ms at the 95th percentile. The scheduler kept nearly all draws on the MCU because SPI transfer costs outweighed the FPGA’s advantage on that route. The biggest gains came from texture placement, caching and faster MCU rendering. A separate diagnostic checked **4.55 million FPGA-rendered pixels** against the CPU with no mismatches.

The latest mixer test used low detail with music and effects at maximum volume. The 95th percentile frame time was 37 ms on the busy route and 33 ms on the quiet route. Neither measured interval had a late audio refill.

See the [hardware measurements](docs/design/doom.md#measurements-on-one-2c53t), [latest mixer tests](docs/design/doom.md#link-hardware-check-with-9-db-more-gain) and [offline verification commands](docs/design/doom.md#offline-verification).

## Credits and licensing

This branch builds on [David Clawson’s OpenScope](https://github.com/DavidClawson/OpenScope-2C53T) and [maksidze’s Doom port for the 2C53T](https://github.com/maksidze/DOOM-2C53T/tree/71284e2d15ea0c5ef113d79b5f4ac27ecc07d3c6). Thanks to **maksidze** and **Stlkv** for [getting the FPGA to start](docs/devlog/2026-08-13-cold-boot-to-scope.md) and to **Nicola Wrachien** for MCUDoomWadUtil.

The firmware is licensed under [GPLv3](LICENSE). Retain the engine’s source notices and the converter’s separate license. Doom and its game data belong to their respective rights holders.
