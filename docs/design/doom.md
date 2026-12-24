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
cc -DSTORE_HOST -Ifirmware/src/doom -Ifirmware/tests/doom firmware/src/doom/store.c firmware/src/doom/packed_game.c firmware/tests/doom/test_store.c -o /tmp/test-store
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

## Compressed full-duplex guest

Build with `make -C firmware guest-doom-link` using the pinned toolchain from the FPGA guest section. This leaves the original GPU and MCU targets available. The output is `firmware/build/doom-link/guest-doom.bin`. The FPGA script builds a private chip database to correct the true dual-port RAM timing labels for DOB and ADB. It does not modify the installed toolchain. Both images must pass the RTL test and the timing checks. Only the Doom bitstreams occupy volatile FPGA configuration memory.

### Clocks and data flow

The MCU sends the next request while receiving the previous result. One result is pinned until the return header, sequence, decoded length and CRC pass. The MCU checks cache ownership before reusing a light slot or column and drains before local draws, plane changes, display and mode changes. The device retires the GPU on an error, replays the pending draw and continues with MCU rendering. A later boot retries acceleration.

The 100 MHz image uses the board oscillator and stock PLL fields with an experimental output divider. Routing must meet 110 MHz on the fast renderer and 66 MHz on SPI. The startup check measures a Gray counter divided by 1024 against the 240 MHz cycle counter and validates known column and span patterns. The second image uses the direct 25 MHz oscillator and the same protocol. The `link` command reports the requested renderer rate, measured rates in tenths of a MHz, fast-path failure code, paired requests, saved payload bytes, polls and packed-game state. Check `gpu` as well. A disabled GPU can still report the last attempted clock.

Reconfiguration while the fast design was active left its old reply tag in the mailbox on the test unit. A failed clock or pixel probe now requests a single restart through a retained SRAM marker. The next boot consumes the marker before trying 25 MHz. A failed second probe or unsafe DMA status leaves the MCU in charge. The diagnostic command `gpu slow` at the idle title requests this same restart with reason 99. A normal subsequent restart tries 100 MHz again. No clock preference goes to flash.

The 4 KiB texture and 2 KiB light memories are unchanged. The fourth 2 KiB block uses separate clock ports for an incoming request and an outgoing result. Request and completion toggles cross domains through two flip-flops. The source holds its data stable until the other side releases ownership. One DMA exchange is active at a time. The SPI master waits for credit before issuing the next request.

| Offset | MCU to FPGA | FPGA to MCU |
| --- | --- | --- |
| 0 | D1 texture, D2 light, D3 column, D4 span, E0 drain or 00 status | Ignore first byte |
| 1 | Next sequence, modulo 256 | 5A ready, 00 busy |
| 2–3 | Slot or upload offset | Previous sequence, then error bit 7, mask bit 6 and high length bit 0 |
| 4–7 | Initial fixed-point position | Low length byte, divided Gray clock and padding |
| 8–11 | Modular step | Padding |
| 12–13 | Decoded count | Padding |
| 14–15 | Stored count, zero for draws | Padding |
| 16–17 | Byte offset of CRC | Padding |
| 18 onward | Stored data then padding | Previous result then padding |
| Last four | CRC over all preceding bytes | CRC over bytes 1 through end of padded data |

Status uses only six bytes. Polls do not transfer ownership. All fields are big-endian. Each direction uses CRC-32/MPEG-2. The payload clock count is the greater of the two stored lengths, with at least one byte. A drain reads the result again without queuing work. The next accepted request implicitly acknowledges it. Input and output use a raw block or a repeat mask. Each mask describes up to eight pixels, low bit first. A clear bit consumes a literal. A set bit repeats the previous value. The first pixel must be literal and unused bits must be zero. The renderer writes a second, raw copy in the unused last 512 bytes of the result bank while shading. It selects that copy whenever the mask would save no bytes. This keeps both formats to a single raster pass.

### Preparing and migrating the game

Use the verified, prepared Episode 1 file from the original installer. The following commands run on the PC.

```sh
python scripts/doom_pack_game.py episode1.wad episode1.dlk
python scripts/doom_pack_game.py --unpack episode1.dlk restored.wad
```

DLK2 contains a little-endian 32-byte header, the contiguous IWAD prefix, a physical offset table and pages of up to 4096 logical bytes. Anchor page boundaries to the first flat. A page is either raw or starts with 32 byte lengths for independent blocks of up to 128 bytes. Shorter stored lengths select mask decoding. Verify the full physical CRC, block bounds and decoded CRC before gameplay. Use the original length and CRC as the logical identity for replay and preferences. The MCU can decode any block without FPGA help. Only matching source data can reuse an encoded block directly. Unaligned sources, composites, evicted blocks and other unmatched inputs use raw uploads. One-sided walls and sprites can prefetch the next direct column into an alternating buffer while drawing the current one. The engine fences the transfer before exchanging buffers. Indexed reads remain synchronous.

By default, the final offset can point to an optional RUN2 extension. Its 20-byte header holds the tag and two ordered, half-open logical ranges in little-endian bytes. The bytes of the two ranges follow consecutively. They cover early sprites and wall patches, so an unaligned wall column can use one SPI2 DMA transfer. During startup the MCU compares both copies against the decoded archive before exposing them. `--compact` omits this acceleration data. On the local Episode 1 conversion, the compact stream takes 6,670,882 bytes and the version with direct reads takes 9,114,866 of the available 9,175,040 bytes.

At level load each wall texture earns one point per use plus one per 128 map units of Manhattan length. Scores saturate at 255. The link build fills the existing internal flash cache in descending score order. It retains the original reservations for geometry, animated textures, switches and pointer tables. When projection rounding points outside a short column, the local renderer repeats the edge texel instead of reading stale bytes adjacent to the source.

The MCU caches the wall descriptor and colormap base for a segment. A local draw reuses the same fixed-point position, step and light table it offered to the GPU. A plane with fewer than 512 visible pixels skips staging the entire flat. The SPI2 read cache has two ways per set and three size classes (16, 96 and 128 bytes). Both the physical address and byte count must match. A failed transfer cannot fill the cache.

The standalone guest probes the AT32 CRC unit with aligned and unaligned packets and all four possible tail lengths. A mismatch selects the software implementation. The `link` report includes `hwcrc`. The CRC unit handles complete big-endian words, and the MCU processes trailing bytes in software. The music synthesizer keeps 256 exponential values in fast flash and reconstructs the other octaves by shifting. The build compares all 3,072 entries against the pinned source before accepting this optimization.

Install the link guest in A with the original game present and OpenScope in B. Confirm both cached images and the title before replacing game data. Leave probes disconnected throughout and keep USB powered. The normal install command refuses to overwrite a committed file. Use the dedicated migration command only with the link guest active.

```sh
python scripts/doom.py migrate --serial SERIAL episode1.dlk
```

This verifies a serial-specific host backup under `~/OpenScope-backups/SERIAL`, checks that both files represent the same logical game and invalidates the outer manifest before changing game sectors. Each reusable sector must match on the PC and device. The guest verifies the stored and decoded streams before committing a new manifest. The host checks protected ranges, including the save banks, journal, settings and fallback slot. The prior backup remains necessary until the migration is verified.

If interrupted, boot the compatible guest into maintenance and supply `--resume-from PATH` pointing to the verified pre-migration dump. To revert, use the same command with the original prepared IWAD, verify the restored game and only then return to the older guest. Never revert an entire external dump over newer saves.

### Offline verification

```sh
python3 scripts/doom_link.py /tmp/local-traces --image firmware/build/doom-link/guest-doom.elf --wad episode1.dlk
DOOM_TEST_PEER=wire python3 scripts/test_doom_arm.py firmware/build/doom-link/guest-doom.elf episode1.dlk 1
DOOM_TEST_PEER=bad-crc python3 scripts/test_doom_arm.py firmware/build/doom-link/guest-doom.elf episode1.dlk 1
DOOM_TEST_CRC=on DOOM_TEST_PREFETCH=1 DOOM_TEST_PEER=wire python3 scripts/test_doom_arm.py firmware/build/doom-link/guest-doom.elf episode1.dlk 1
DOOM_TEST_CRC=broken DOOM_TEST_PEER=wire python3 scripts/test_doom_arm.py firmware/build/doom-link/guest-doom.elf episode1.dlk 1
DOOM_TEST_MOTION=1 DOOM_TEST_PREFETCH=1 python3 scripts/test_doom_arm.py firmware/build/doom-link/guest-doom.elf episode1.dlk
python3 scripts/test_doom_arm.py firmware/build/doom-link/guest-doom.elf episode1.dlk -4
cc -std=c11 -O2 -Wall -Werror -Ifirmware/src/doom firmware/tests/doom/wad_cache_test.c -o /tmp/wad-cache-test
/tmp/wad-cache-test
cc -std=c11 -O2 -Wall -Werror -DSTORE_HOST -Ifirmware/src/doom -Ifirmware/tests/doom \
  firmware/src/doom/{store,packed_game}.c firmware/tests/doom/test_store.c -o /tmp/store-test
/tmp/store-test /path/to/pre-doom-backup.bin episode1.wad episode1.dlk
```

Keep traces local. Motion mode reports a hash of 120 consecutive frames per map and the volume of requests before the SPI2 cache. The normalized byte model holds overhead fixed for comparisons. The V2 model includes a six-byte poll per transaction, 18 header bytes, four CRC bytes, at least one payload byte and a final drain. Its best case assumes every beneficial upload has precompressed data. Real transfers can require extra polls and drains. The wire peer exercises the compiled packet handling against an independent protocol model. Compare automatic mode and CPU mode on the same installed game with the existing GPU benchmark commands. Forced check mode includes independent pixel verification. Link firmware resets GPU counters at the start of the timed interval. A pilot that first qualifies during the timed route is included. The saved byte count describes payload compression before padding. Use the actual wire byte counter for transport comparisons.

```sh
python scripts/doom.py gpu --serial SERIAL --link --mode auto
python scripts/doom.py gpu --serial SERIAL --link --mode cpu
python scripts/doom.py gpu --serial SERIAL --link --mode check
```

### Measurements on one 2C53T

These are short E1M1 routes at full detail with sound effects. Music is off except where indicated. Each route covers about six seconds of measured gameplay after warmup. Timing quantization can put a measured rate slightly above 35. The reference guest used the old FPGA protocol and the original prepared game.

| Build and route | FPS |
| --- | ---: |
| Reference automatic, busy | 30.59 |
| Reference MCU, busy | 31.17 |
| Link with original game, busy | 30.48 |
| Link with direct reads, automatic, busy | 34.55 |
| Link with direct reads, MCU, busy | 34.55 |
| Link with direct reads, automatic, busy with music | 33.90 |
| Link with direct reads, automatic, quiet | 35.06 |
| Link with direct reads, forced pixel verification, busy | 13.18 |

Automatic mode on the busy route presented 207 frames in 5.992 seconds. Median frame time was 29 ms, p95 was 36 ms and the slowest was 39 ms. The firmware reported zero lost time and zero late audio updates in the measured interval. The two GPU pilots returned only 176 pixels. The speedup comes from the game layout, cache placement and MCU work. The link did not improve sustained throughput over the updated MCU path on this route.

Forced verification checked 4,551,928 returned pixels across walls, spans and posts. It recorded 71,857 paired transactions, 923,464 bytes of overlapping payload, 496 precompressed uploads and 10,752,801 wire bytes with no replay. This diagnostic also spends CPU time checking every result. It cannot predict unverified GPU speed.

The 27-frame trace sample across nine maps predicts a minimum of 18.13 ms per frame on SPI3 with raw V2 payloads, 13.87 ms with only replies compressed and 11.51 ms with all useful masks available. Those figures cover transfer time alone. They exclude rendering, queue waits, CPU-side checks and LCD output. A hardware throughput comparison would need a new route if the workload changes.
