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

## Doom audio

The experimental louder build boosts music by 18 dB and effects by 15 dB before peak control. Both gains increased by 9 dB. The music and effects sliders still feed the original engine. The six preference bytes, meter continuity driver, 11,025 Hz PWM driver and 2,048-sample ring are unchanged. The adaptation in `scripts/doom_engine.py` combines music and up to eight effects before converting to unsigned 8-bit PWM. An effect already in flight becomes silent at zero effects volume and its position continues to advance.

The accumulator uses four fractional bits per output count. Music gets an extra factor of 5,786/4,096 before summation. The worst-case magnitude of 2,893 + 8 × 2,032 = 19,149 fits in a signed 16-bit sum. The 512-sample block reuses the 1,024 bytes of OPL scratch after generation. Each refill advances channel time once and writes each of 1,919 future positions once. Reads stay within the lump payload, including an odd final byte at stride two.

The filter adds 13/64 of the difference between the current input and the input two samples earlier. It boosts 2,756 Hz by 2.96 dB and leaves DC and Nyquist unchanged. In a phone recording of 91 buzzer tones at 40% duty, the strongest fundamental was the 2,750 Hz step. The 3,750 Hz step was 2.3 dB below it. Phone placement and the different continuity drive signal limit how closely these readings describe game playback. Filter history crosses block boundaries within a refill. Each refill bypasses the filter for the first two samples so overlapping refills cannot feed back previously processed data.

The common gain is 23,034/4,096. The mixer then lifts quiet samples of both sources together. Up to 16 counts from the silent center, the multiplier is 4/3 (+2.50 dB before rounding). Between 16 and 48 counts, let `u = (48 − magnitude) / 32`. The multiplier is `1 + u²(3 − 2u)/3`. Its slope is zero at both ends, so the extra gain tapers off smoothly. Soft saturation now starts at 48 counts, down from 80. For an excess of x above 48 the limiter adds 79x/(79+x) counts. The output approaches 127 counts on either side of silence. The increased gain can make dense passages sound rougher.

The curve has no gain history. A shot may cover the music while the sounds overlap. After the last two samples of EQ history pass, an identical background produces the same bytes as it would have without the shot. Each overlapping refill can repeat this calculation independently. The curve uses integer arithmetic with one wide multiply in the transition region. It needs no new buffer, heap allocation or timer changes.

The table isolates the compression curve. Each row starts at the same magnitude after applying the common gain.

| Magnitude after common gain | Previous output magnitude | New output magnitude |
|---:|---:|---:|
| 0 | 0 | 0 |
| 16 | 21 | 21 |
| 32 | 41 | 37 |
| 48 | 56 | 48 |
| 64 | 67 | 61 |
| 80 | 80 | 71 |
| 96 | 92 | 78 |

For the numeric checks on Linux or WSL, run the following from the repository root.

```sh
python3 scripts/doom_engine.py
python3 scripts/test_doom_audio.py
```

The host test builds the adapted refill with bounded flash reads and stubbed hardware. In the cancellation case, four positive effects followed by four equal negative effects drove the original intermediate clamp to a final byte of 0. The new mix returns 128 in either tested order. A separate reference checks every input magnitude on both sides of silence. Two bursts over a quiet background exercise recovery across block and ring boundaries, including a partial refill of the same samples. Other checks cover both gains, filter response, mute, pause, sample-counter rollover, stride, exhaustion and deadline reporting.

With Arm GNU 14.2.1 and the same link bitstreams, the link image grew from 463,808 bytes at `5a7da9a` to 464,872 bytes at +3 dB and 464,980 bytes with separate gains and EQ. All passed the 495,616-byte limit and RAM installer walk. The link build added 40 bytes of BSS and GCC reported 1,224 bytes of static stack for `updateSound`, up from 1,112. The mix allocates no heap memory.

From an idle title on the link build, request mixer counters with the existing route command.

```sh
python scripts/doom.py gpu --serial SERIAL --detail low --link --mixstat --music --route quiet
python scripts/doom.py gpu --serial SERIAL --detail low --link --mixstat --music --route busy
```

Omit `--music` for effects alone. The bench temporarily sets effects to 15 and music to 15 or 0, then restores the previous levels and detail. The `mixstat` command reports the measured interval after warmup. `first` and `full` are maximum first-block and whole-refill durations in 11,025 Hz sample ticks. Divide `ticks` by `refills` for the mean. A block finishing at or after its first slot increments `late_blocks`, a conservative deadline check. `abs_sum / samples` gives mean absolute output around 128 and `limited / samples` gives the fraction above the knee. They count all refill computations, including revisited slots. `music_clips` counts out-of-range synth values before the existing signed 16-bit clamp.

The USB shell command `mixrun MUSIC SFX` runs the busy route once at low detail with two temporary slider values from 0 to 15. Start from the idle title. For example, `mixrun 8 0` checks music alone and `mixrun 0 0` checks silence. Wait for `benchstat` to report `bench=0` and `title=1`, then read `mixstat`. In `benchstat`, `music` and `sfx` describe the run. The fields `current_music` and `current_sfx` show the live settings so you can verify restoration without writing preferences.

### Link hardware check with 9 dB more gain

The 465,200-byte image (CRC32 `862AE3B4`) was checked once per route with the packed game, automatic rendering, low detail and both sliders at 15. The previous means are from the three passes per route on `D39A0FE3`. These measurements describe calculated digital samples including revisited slots. The listener found the new mix acceptable. Acoustic loudness and distortion were not measured.

| Route | Previous mean | New mean | Change | Peak | Above 48 counts before saturation | p95 frame |
|---|---:|---:|---:|---:|---:|---:|
| Quiet | 10.54 | 22.80 | +6.70 dB | 106 | 21.3% | 33 ms |
| Busy | 26.93 | 47.01 | +4.84 dB | 121 | 46.8% | 37 ms |

Both measured intervals had zero late blocks, late refills and synth clips. The lifetime service-gap counter increased once per run outside the measured interval. The longest first block took 63 of 128 available ticks. The mixer stack frame remained 1,224 bytes.

### Earlier link hardware comparison with the shared gain curve

The 465,196-byte link image (CRC32 `D39A0FE3`) adds 216 bytes over the 464,980-byte reference (`354A87DB`). Both use 1,224 bytes of static stack in `updateSound`. The new build uses 227,392 bytes of BSS, eight bytes less after removing two benchmark globals. On both builds the minimum free heap was 3,688 bytes and the game stack had 3,186 words free at its low point.

The same scope ran each combination three times per image with the packed game, automatic rendering, low detail and effects at 15. Each row gives the mean absolute digital magnitude over all calculated samples, the largest peak and the median of the three per-run 95th percentile frame times. Peak and frame time matched across the two builds in every row.

| Route | Music | Previous mean | New mean | Change | Peak | p95 frame |
|---|---:|---:|---:|---:|---:|---:|
| Quiet | 15 | 8.06 | 10.54 | +2.33 dB | 91 | 32 ms |
| Busy | 15 | 22.97 | 26.93 | +1.38 dB | 120 | 37 ms |
| Quiet | 0 | 0 | 0 | Silence | 0 | 30 ms |
| Busy | 0 | 19.46 | 22.62 | +1.30 dB | 119 | 36 ms |

Across 24 measured intervals the synth clip, late block and late refill counters stayed at zero. Each build recorded 12 service gaps outside the measured intervals. On the new build the first block took at most 62 of 128 available ticks. The longest refill took 73 ticks. With music on, the share above the knee changed from 0.021% to 0.020% on the quiet route and from 5.14% to 5.25% on the busy route.

Five extra busy passes checked slider pairs (music, effects) of (0, 0), (1, 1), (8, 8), (8, 0) and (0, 8). Peak magnitudes were 0, 29, 112, 40 and 111 respectively. Both settings returned to 15 after every pass and remained at 15 after reboot. The two stored preference records were unchanged.

The listener described the result as acceptable but still somewhat quiet. This prompted the extra 9 dB experiment. The dB figures compare digital magnitudes. No matched acoustic recording was available for this comparison.

### Earlier link hardware results with +9 dB music, +6 dB effects and EQ

One pass per route used the packed game at low detail with automatic rendering and both sliders at 15. The quiet passage's mean absolute digital magnitude rose from 3.74 to 8.05 counts. The busy passage rose from 14.87 to 23.02 counts. Acoustic loudness depends on the piezo and listening position.

| Route | FPS | p95 frame | Peak magnitude | Above knee | First block |
|---|---:|---:|---:|---:|---:|
| Quiet | 34.21 | 33 ms | 91 | 0.018% | 55 ticks |
| Busy | 33.54 | 37 ms | 120 | 5.18% | 62 ticks |

Both measured intervals had zero synth clips, late blocks and late refills. The lifetime service-gap counter increased once per run outside the measured interval, as on the previous build.

### Earlier link hardware results at +3 dB

The scope ran three passes per row with the packed game, automatic rendering, low detail and effects at 15. The music setting was either 0 or 15. Each pass measured about six seconds after warmup. The table shows ranges across passes and the worst first-block time.

| Route | Music | FPS | p95 frame | Peak magnitude | Mean magnitude | Above knee | First block |
|---|---:|---:|---:|---:|---:|---:|---:|
| Quiet | 0 | 35.05 | 30 ms | 0 | 0 | 0% | 4 ticks |
| Busy | 0 | 34.54–34.71 | 36 ms | 111 | 13.50–13.52 | 1.23% | 5 ticks |
| Quiet | 15 | 34.22–34.25 | 32 ms | 47 | 3.73–3.74 | 0% | 59 ticks |
| Busy | 15 | 33.71 | 36 ms | 113 | 14.86–14.88 | 1.21–1.22% | 61 ticks |

Across all 12 measured intervals, the synth clip, late block and late refill counters stayed at zero. The lifetime service-gap counter increased by one per run outside the measured interval. The longest first block took 5.53 ms of the 11.61 ms lead. The slowest full refill took 69 ticks (6.26 ms). Minimum free heap was 3,688 bytes and the game stack had 3,186 words free at its low point.

The uniform +3 dB boost was still quiet by ear, particularly compared with the continuity tone. The quieter route showed enough headroom to raise the music independently.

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
