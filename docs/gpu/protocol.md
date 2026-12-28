# GPU scanline protocol

The [MCU encoder](../../firmware/src/gpu/raster.c), [SPI interface](../../fpga/rtl/gpu_test.v) and [span engine](../../fpga/rtl/gpu_span.v) ship together. The game loop owns simulation and the camera. The MCU clips and projects geometry, bins visible triangles by row and encodes spans. The FPGA interpolates color, depth and texture coordinates, then tests depth and cutout, blends and writes the next row while sending back the previous row.

```text
MCU                       SPI3 full duplex               FPGA
scene -> row encoder -> command A or B ---------------> span processor
                             |                              |
                     CPU fills other packet             RGB + Z
                             |                              |
LCD <- XMC <- DMA1 CH1 <-----+---- previous RGB565 row <----+
```

## GPU 2.0

ARC3 trial boot probes `4707` for `0214` before accepting the game package. The USB banner retains the GPU1 prefix and advertises `gpu2`, `gpu21`, `park`, `replay` and `idx`. Racing uses four resident material pages per course. Changing the verge at a sector boundary replaces only page 3 with four transactions tagged 250 through 253. A cold pack upload sends 18 full transactions, each with 64 four-word updates. Tags 236 through 253 cover 1,024 packed texture words followed by 128 palette entries. Keep CS and ACK checks on every transaction. Only reuse a binding after a complete acknowledged presentation and final DMA drain. A new session, failed transfer or course change requires the upload again. Comparisons always replay the pack.

GPU 2.1 adds `7100 flags light delta`. Bits 1–0 select a page. Bits 3–2 shift the wrapped coordinates right by 0, 1 or 2 bits for 32, 16 or 8 texels. The value 3 is reserved. Bits 4 and 5 offset U and V by 16 texels for the smaller tiles. Bit 6 enables ordered dithering between adjacent light ramps and bit 7 supplies row parity. Banked road sections use three spans with perspective-correct endpoints. The close car is a separate RGB565 pass on the MCU after row expansion. Raw raster comparisons exclude this pass. USB snapshots include it.

GPU 2.2 advertises `gpu22` alongside `gpu21` on managed rally builds. The FPGA image travels inside the Arcade package. Use the paired encoder and FPGA together. The original boot probe alone does not identify the new commands.

For a horizontal material span, replace the `7100` and `4000` setup tuples with `72pp U dU packed`. The low byte `pp` holds the same flags as the second word of `7100`. The last word contains starting light in bits 15–10 (unsigned Q3.3), the vertical texel in 9–5 and a signed five-bit step in 4–0 (−16 to +15 in 1/256 ramp units). This clears the V increment. The encoder clips U and light together, rounds the initial light and limits the gradient to keep the far endpoint in range. The following indexed span still supplies depth and optional texel-zero cutout.

`73pp` also applies 50% screen-door coverage. A pixel writes only when its X parity differs from bit 7 of `pp`. Supply the row parity there for a checkerboard. Rejected samples leave colour and depth untouched, so this effect remains compatible with indexed returns. Either legacy material command clears coverage. The compact form saves four 16-bit words per setup and helps more rows fit the 156-word indexed limit. Packet length only falls when a row qualifies for the short transfer.

Send `7000 page light delta` before the UV state and indexed span. Each 32 × 32 page consumes 256 words. U and V wrap at 32 texels. Light is unsigned Q3.8, with signed steps of 1/256 per pixel. The encoder adjusts both U and light when clipping and rejects endpoints outside 0 through 2047. The source index selects one of 16 entries in the current light ramp. In a material row the token is `0x80 | (ramp << 4) | texel`, while flat spans retain their tuple index. A monochrome half-bright span cannot share the same upper palette with a material. Use RGB565 for incompatible combinations, color interpolation and blends.

The racer reserves RGB565 `0xf81e` for the distant background on sky rows. After expansion or RGB readback, the MCU replaces just those pixels with the panorama and sky gradient. Snapshot comparison happens before that substitution. Readback, preview and panel DMA all use the same compositor.

## Submitting a frame

See [raster.h](../../firmware/src/gpu/raster.h) for public types. Allocate one scene in static storage. It includes a union for either 1,100 triangles or the voxel renderer's second 160 by 120 field. Use one renderer at a time.

1. Call `scene_begin` with a clear color. Set a half-open viewport before submitting geometry and leave it fixed through presentation. The default covers the panel. Assign `sky[y]` to override a row's background.
2. Submit `face` for view-space positions, `triangle` for projected vertices or `rect` for a quad. Positive Z faces forward, the near plane is 1, and larger projected reciprocal depth wins. The origin is at the top left. Coverage uses pixel centers. Equal depth replaces the stored pixel. Solid rectangles take one queue entry. The `face` path uses depth slopes automatically. For a projected triangle, set `GPU_DEPTH_SLOPE` to interpolate integer depth from the two covered endpoints. The default projected path approximates depth in constant segments.
3. For Gouraud shading, use `illuminate` for per-vertex diffuse light and fog, then pass projected points and colors to `lit_triangle`. For indexed textures, bind one 32 by 32 tile with `texture`, then use `mesh_face`. Submit indices 0 to 15 and 16 RGB565 colors. Coordinates wrap every 32 texels. The MCU starts with up to 48 samples per span and halves the interval until its estimated perspective error is at most 40/256 of a texel before rounding. It evaluates perspective at the first and last covered sample and interpolates affinely in between. The texture and Gouraud modes are separate.
4. Use `GPU_BLEND | GPU_NO_WRITE` for 50% transparency. The MCU sorts up to 32 active transparent triangles by mean reciprocal depth after the opaque pass. Intersecting surfaces can still require splitting. `GPU_MASK` rejects palette index zero or clear mask bits. Use `layer` for optional background and foreground spans, including `bar` and `caption`. The built-in 4 by 5 HUD glyphs reserve mask row 63 while drawing text.
5. The [presenter](../../firmware/src/gpu/present.inc) submits any atlas uploads first. It calls `encode_line` in increasing row order and exchanges the packets. It checks ACK, error bits and tag before accepting each row. When comparing, it interprets that row's original packet before the CPU reuses its buffer. Compare mode stops on the first mismatched pixel.
6. Start a new scene for the next frame. Queue overflow increments `skipped`. The hardware runner treats this as an error. It returns to the launcher and selects the 30 MHz profile after an error.

## Wire format

SPI mode 3, 16 bits, most significant bit first. Hold CS low for four header words followed by 320 payload words. CS high resets the transfer framing. The first result after configuration has no valid predecessor. Issue only one transaction at a time. The first rising edge consumes the prior acknowledgment, even if the new header is interrupted. A payload must end on exactly the last bit of word 320. An extra clock invalidates that acknowledgment. After an interrupted frame, resubmit the texture state and render from the first row.

| Word | MOSI | MISO |
| --- | --- | --- |
| 0 | `4704` | Ignore |
| 1 | Three frame bits in 10:8 and row in 7:0 | `4751` |
| 2 | Reserved, send zero | Error bits 15:12, complete bit 11 and previous 11-bit tag |
| 3 | CRC-16/XMODEM of the 640 payload bytes | `9800` OR current tag |
| 4 to 323 | Eighty four-word tuples | Previous row, RGB565 |

Error bits from high to low indicate CRC mismatch, unfinished pipeline or occupied drain slot, invalid command or bounds, and overlapping spans. A short or overlong payload invalidates the completion flag. Reject the frame on any error. The CRC protects incoming commands. Only the comparison path checks every returned pixel. The test-pattern generator retains its own `4701` format.

For the original single-tile path, upload the indexed tile in four packets tagged 250 through 253, each with 68 updates. Discard the returned data during setup and row zero. Send rows 0 through 239, then an empty packet tagged 240 to retrieve row 239. With full RGB565 returns and no tile upload this costs 156,168 bytes per direction per frame. A full-size return with a texture upload uses 158,760. The [indexed racing path](#indexed-racing-returns) subtracts 320 bytes for each shortened transfer. At 48 MHz the corresponding wire ceilings are 38.42 and 37.79 frames/s before header gaps or computation.

| Tuple opcode | Word 1 | Word 2 | Word 3 |
| --- | --- | --- | --- |
| `0000` | Zero | Zero | Zero |
| `1000` | Texel word 0 to 1023 | Four 4-bit indices, first in low nibble | Zero |
| `2000` | Mask row 0 to 63 | Sixteen bits, first in low bit | Zero |
| `3000` | Palette slot 0 to 15 | RGB565 | Zero |
| `3100` | Palette slot 0 to 127 | RGB565 | Zero |
| `72pp` / `73pp` | U origin | U step | Light, V texel and gradient |
| `7100` | Page and filter flags | Initial Q3.8 light | Signed light step |
| `7000` | Material page 0 to 3 | Initial Q3.8 light | Signed light step |
| `4000` | U origin | U step | V origin |
| `5000` | R step | G step | B step |
| `6000` | V step | Depth step | Zero |
| Bit 15 set | End, mask row and shade flag | Initial depth | RGB565 |

A span starts at the inclusive nine-bit X in word 0. Bits 14 to 9 enable blend, suppress depth writes, halve the color on zero mask bits, discard transparent texels, use the indexed tile and apply a depth slope. Word 1 holds the inclusive end at 8:0, mask row at 14:9 and Gouraud enable at 15. Depth zero clears. Color increments use wrapping fixed point with 11, 10 and 11 fractional bits. U and V use 8.8 fixed point. State is latched at span issue. Coordinate and slope registers reset at each header.

Each tuple gives the span engine 64 clocks. The scheduler accounts for the two pipeline stages and reserves the final tuple for drain. State writes can use idle cycles while the current span runs. Color and depth use synchronous RAM. A second copy of the active color row gives the blender a read port while the first memory shifts out the completed row.

## Row reuse

When the USB banner contains `city`, Palm Quay occupies the second game slot. The existing transport IDs for `islandcheck`, `island` and `islandfast` stay unchanged. The handheld uses `islandfast`, with 120 background rows plus a drain packet. The MCU duplicates each background and draws the character or car and HUD separately for each physical LCD row. The `island` development path and single-frame comparisons still send all 240 rows plus a drain packet. The FPGA draws road and sky spans. The MCU composites the textured buildings, actors, player and HUD after palette expansion. Use `python scripts/gpu_capture.py SERIAL citycheck 2 delivery.png` for the first job. Presets 0–7 cover free roam, walking, delivery, waterfront, pursuit, map, pause and an on-foot pursuit.

On legacy voxel builds the `islandfast` path uses the same wire format. It numbers packets in submission order so a skipped row cannot cause two consecutive operations to use the same FPGA bank. Where two terrain rows match and neither has an overlay, it submits one row and duplicates the result in SRAM. Alternating DMA buffers hold up to 640 pixels each. The MCU waits for the previous LCD transfer before starting the next one and drains the last transfer before returning. The launcher uses this path. The `island` benchmark still sends every row.

The experimental `race192` and `race120` trials use the same DMA pipeline. During racing they send four scene rows per five or one per two, respectively. All 320 columns are already available, so there is no horizontal downsampling. The upper and lower instrumentation, start, pause and results stay at full resolution. The paths send 204 or 147 packets per racing frame, including the final drain, compared with 241 for native. A skipped row can contain the leading edge of a triangle. The active list still consumes its starts in order. Only the scenery is approximated.

## Diagnostics

Use a single USB client. The parser accepts at most 63 printable characters and a line ending. A split line with a gap longer than one second is rejected. For all race paths, presets 0 through 7 select Night Run. Add 8 for Red Mesa. The last preset on each course shows results. The development console is for trusted hosts. Commands end with a newline. A `?` response starting with `GPU1` advertises the available paths. `gpu_bench.py` records full frame timings in JSON Lines.

| Request | Result |
| --- | --- |
| `status`, `clock` | Counters, supply estimate, clock and tick information |
| `profile` | Payload words, row peak, primitive count, scene setup, encoding and overlapped column times in microseconds, packet count and quality transitions |
| `times OFFSET` | After stopping, up to 24 durations in core cycles. Offset zero is the oldest of the last 4,096 frames. |
| `city` | Palm Quay tick, car (0 on foot), cash, jobs completed, pursuit ticks, pause, map, job ticks remaining position in metres, health, alert level, weapon index, ammo, shots and officer deployment. Timers use 100 ticks per second. |
| `race`, `island` | Progress and session counters. In a rally build `t` counts 10 ms ticks, `best` and `ghost` use ms and `trial` indicates championship. The legacy lap and position fields remain at 1. |
| `vehicle` | Body, preview timer, replay flag, camera angle and samples in the tape |
| `rally` | Event kind, metres, gear, RPM, longitudinal cm/s, yaw rate in milliradians/s, camera, notes, assists, damage, penalties and finish in ms, gates and landings. Drift-capable guests append `drift` (enabled), `slip_deg` (signed body sideslip, positive right) and `slide_ms` (current continuous slide). `tc` reports effective traction control. |
| `physics` | Driving ticks, average and peak core cycles spent in race_tick, peak ticks due at dispatch |
| `drive 0` through `drive 9` | With `gpu22`, 0/1/4 benchmark the WMB 60E on each stage, 2 tests FWD on gravel and 3/5 test AWD on tarmac/snow. Modes 6–9 test chase, bonnet, bumper and cockpit in practice. Each uses a separate RAM ghost bank and includes sound. Earlier rally builds swap the RWD and AWD assignments and lack 9. Circuit guests support 0–5 only. |
| `stats2` | Maximum primitives and active list, cheap row retries, uploads, deadlines missed, minimum full-second frame count, quality changes and worst-frame details |
| `hist OFFSET` | While stopped, read up to 32 of 512 frame-duration bins spaced 100 µs apart. The last includes all durations ≥51.1 ms. |
| `pilot 0`, `pilot 1` | Run one silent stage on Pine Ridge or Copper Pass. Requires idle controls and at least 3.50 V. Stops at results or after 240 seconds. |
| `input` | Local and injected masks, input frames, largest observed press-to-transfer interval and scan losses |
| `usb` | Recovered OUT completions, stalled IN transfers and forced re-enumerations |
| `audio` | Mixer state, consumed samples, underruns and clipping |
| `pad MASK MS` | Temporary key state, maximum 3,000 ms. Bit positions match the button IDs in ui.h. POWER is excluded. Zero releases the keys. |
| `stop` | Exit an active run |
| `pll 192`, `pll 240` | Select an idle clock profile. The SPI divider is applied separately. |
| `fw info` | Running size, CRC32 and staging limit at the 240 MHz launcher |

Scene setup, encoding and column rendering overlap DMA to different degrees. Their sum is not the frame interval. An input interval ends at transfer completion and excludes panel scanout. Profile counters describe one bounded run. Long interactive sessions can wrap counters. The quality controller steps down after 250 ms of frames over 33.333 ms and restores a step after 3.5 s under 29.5 ms. It keeps the HUD and SPI frame size fixed, reducing distant scenery, shading or voxel columns. The lowest voxel setting casts 80 columns.

## Indexed racing returns

The default FPGA and MCU builds include indexed returns. The `idx` capability in the USB banner indicates automatic format selection. Racing, including comparisons and reduced row modes, uses indexed transfers where possible. Palm Quay uses indexed transfers in both play paths. Legacy Beacon Isle and the cube default to RGB565. The long USB `pilot` benchmark always uses RGB565 to keep the race within its 4,096 timing slots.

From the idle launcher, `index 1` requests indexing for USB trials and `index 0` forces RGB565. Use `index 2` to restore automatic selection. Handheld launches always select by game. The `index` query reports enable state, shortened packets, tagged returns and expansion cycles for the most recent run. See the [measurements](benchmark.md#lossless-8-bit-return-experiment).

* Header word 2 bit 15 requests tagged storage for the **new** row. On legacy rows each visible pixel uses the command tuple number in bits 6:0 and the half-bright texture flag in bit 7. The MCU knows both colors. The GPU 2.0 material format above also allows indexed texture returns.
* The opcode selects how to return the **previous** row. Use `4704` for RGB565, `4705` for 160 words of indices (first pixel in the high byte), or `4706` for the same indices followed by 160 ignored words when the new commands need extra room. Each transfer also includes its four header words. The MCU checks both command length and FPGA drain time before shortening. The short CRC covers only the transmitted payload.
* Rotate three palettes for the row being expanded, the row returning and the row being drawn. Expand the prior result before building the next palette. DMA2 presents alternating RGB565 buffers while SPI3 continues, then the last buffer drains. The comparison path expands immediately into a buffer for verification.
* Per-direction bytes equal `648 × packets − 320 × shortened`. The benchmark client uses the shortened count when the firmware advertises `idx`.

Run from the repository root with the usual GPU prerequisites. These commands produce the indexed build and run the simulations. They do not install firmware.

```sh
export INDEX_TEST=1
bash fpga/build_gpu.sh
make -C firmware -f gpu.mk -j8 MANAGED=1 build/arcade/arcade.arc3
MANAGED=1 bash scripts/gpu_target.sh
python3 scripts/test_gpu_target.py firmware/build/arcade
bash scripts/gpu_replay.sh --capture firmware/build/arcade/target.capture
bash scripts/gpu_replay.sh
```

With the indexed guest installed and idle, run `python scripts/gpu_index_test.py SERIAL new-results.jsonl`. This switches the two standard clock settings, checks the comparison frames and runs the timed presets. It returns to the 240 MHz launcher clock and automatic mode on normal completion.
