# GPU 2.0 and the Arcade racer

Technical implementation plan for `gamedev` at `17adf08` • Target hardware FNIRSI 2C53T • [Implementation and measurements](gpu-2-results.md)

## 1. GPU 2.0 starts with a playable proof

Build a 10-second drive through **Night Run’s tunnel exit** before producing a full asset library. Put all four cars in view, travel from shadow into lit asphalt, pass a gantry and enter a bend. This one sequence tests texture stability, road perspective, occlusion, lighting transitions, reflections, competing cars and the busiest rows. Keep a second fixed camera at the Red Mesa grid to expose daylight shading and aliasing. Match the baseline camera poses exactly for before-and-after comparisons.

Aim for the look of a good original PlayStation-era arcade racer at **320 × 240 and sustained 30 FPS**. The visual priorities are a stable, textured road rushing toward the player, a convincing car silhouette with moving highlights, and scenery that conveys speed and distance. Keep the existing driving model, 100 Hz simulation, three-lap races, Time Trial, ghosts, launcher, native HUD and Beacon Isle. Use original artwork, vehicles and tracks.

The main engineering decision is whether the current FPGA can return textured, lit pixels as eight-bit indices at race speed. Build and measure this before increasing the polygon budget. Keep the current renderer buildable as a reference throughout development.

### Visual reference

| Current Night Run tunnel | Current Red Mesa grid |
| --- | --- |
| ![Current blue tunnel, yellow car and solid road bands](tunnel.png) | ![Current four-car formation passing the Red Mesa gantry](mesa.png) |
| Track the road seams through the bend. The lamps should light the walls, road and car in sequence. | Keep individual cars readable against the light ground. Break up repeated rock silhouettes and tie shadows to the road. |

These are existing project images. For the proof, add matching captures from the current and proposed builds plus a short moving comparison. Inspect at the physical display size and at integer magnification. Judge shimmer, lighting transitions and popping in motion.

### Baseline and acceptance

| Quantity | Current evidence | Proposed release gate |
| --- | --- | --- |
| Native racing views | 57.54–66.41 completed frames/s across eight four-second presets on the installed ARC3 build | ≥30 FPS on each native preset and each continuous three-lap run, including sound |
| Native frame timing | Worst preset p99 19.58 ms, Red Mesa grid | Unpaced p95 ≤30 ms, p99 ≤33.33 ms per run. Flag any gameplay frame over 40 ms. No stalls over 50 ms |
| Timing budget | 240 MHz core, 60 MHz SPI3 | 8 million core cycles in 33.33 ms. Keep ≥3 ms typical margin. No further overclock |
| Commands | 316 usable 16-bit words per row, 156 for a shortened transfer. Existing close formation stress peaked at 280 | Both encoded and scheduled lengths ≤316, zero dropped mandatory spans. Aim ≤284 on crowded rows |
| Scene queue | 1,100 primitives, 192 active on a row, 32 sorted translucent primitives per row | Plan for ≤950 queued, ≤160 active, ≤20 translucent. Hard limits remain enforced |
| FPGA | Four of four block RAMs allocated. Current indexed build routed at an estimated 79.78 MHz for a 66 MHz constraint | Route at ≥66 MHz with all checks enabled. Prove the 60 MHz link on the board with zero pixel, tag, CRC or DMA errors |
| App flash | 121,032 bytes used of 446,464, including the FPGA | ≤415,744 bytes for release, retaining 30 KiB spare |
| SRAM | Linked end including reservations 0x2002B7F8, stack boundary 0x200379C0, gap 49,608 bytes | Add ≤24 KiB static storage initially. Retain ≥16 KiB linker gap, check task stacks, interrupt stack, heap and DMA ownership separately |

The frame budget is for completed presentations. LCD scanout is separate. At 30 FPS, input through the last LCD DMA completion must fit within 33.33 ms including any pacing waits. Report rendering time, presentation intervals and missed deadlines separately. Gate native mode at 240/60, the current above-rating SPI profile. Keep the 240/30 and 192/48 options working and report their results independently. No 30 FPS claim for those profiles until measured.

[Current frame pipeline](../../firmware/src/gpu/present.inc) · [Wire format](protocol.md) · [Stress results](benchmark.md) · [ARC3 limits](arcade-updater.md)

## 2. Make texture memory useful

### Frame ownership

```text
Offline packer -> flash assets -> visible sectors and material bindings
                                      |
MCU   tick -> camera -> clip and bin -> budget row N -> encode packet N
                                                            |
SPI3  MOSI sends packet N  --------------------------------> FPGA
      MISO returns completed row N-1 <---------------------- RGB or tags
                          |
MCU   validate ACK -> expand with palette N-1 -> free returned packet
                          |
XMC   LCD DMA sends row N-1 while CPU prepares the next work
```

Treat every packet as owning a frame ID, submitted row number, source scanline, return format and palette generation. Track uploads and final drain separately from visible work. Exchange buffer ownership only after the associated DMA completion. Keep input sampling independent of the LCD queue.

### 2.1 Establish the occupancy and timing baseline

- Archive hashes of firmware, packed bitstream, build flags, tool versions and route seed. Save the existing gameplay traces, timing JSON, screenshots and a fixed input replay with a scene version. Use the same game ticks for all comparisons.
- Check the actual mapped cells in `fpga/out/gpu-index/pnr.json`. The current four dual-port blocks back `lines`, `surface`, `depth` and `texels`. The texture array uses only 256 × 16 logical bits. The routed texture block uses 18-bit ports. Synthesize a minimal 1,024 × 16 replacement and inspect the resulting primitives before relying on that packing.
- Record pre-pack and final utilization separately. The current placement log and final report count LUTs differently. Compare the same report stage across builds. Preserve the color mirror used by blending, the two returned rows and full depth precision.
- Extend `scripts/gpu_report.py` and the bounded profiler with row histograms, state tuples, span counts, drain padding, peak active geometry, short/full/tagged rows, bytes transferred, upload bytes and time, palette misses, expansion cycles, optional reductions, audio underruns and frame deadlines. Aggregate on the device and export after the run. Keep both USB and audio costs visible.

### 2.2 Four-page texture bank

In [gpu_span.v](../../fpga/rtl/gpu_span.v) prototype a 10-bit word address. Each 32 × 32 tile takes 256 words, four 4-bit texels per word. Address with `{page[1:0], v[4:0], u[4:2]}`, then use `u[1:0]` for the nibble. Latch page and UV state at span issue. Delay texel, mask, light, depth, tuple ID and write address by the same pipeline latency.

| Page | Night Run proof | Red Mesa proof |
| --- | --- | --- |
| 0, pinned | Fine asphalt with repaired seams | Weathered asphalt |
| 1 | Kerbs and light strips | Painted kerbs and gravel |
| 2 | Tunnel wall or concrete | Stratified rock or retaining wall |
| 3 | Signs and windows, four 16 × 16 regions | Signs, brush and chevrons |

Keep slot 0 compatible with the original cube path. Preserve the independent 64-word monochrome mask store, including the HUD glyph row. Never overwrite an active texture during drawing. If four pages fail resource or timing checks, try two pages and then a single bank of four 16 × 16 subtiles. Choose based on routed timing and the tunnel proof.

### 2.3 Command format, cache and synchronization

Keep mode 3, 16-bit words, one row of return latency and the three existing lengths. Give v2 a distinct capability query and response. Unknown capabilities must fail the ARC3 trial before publication. Keep the established pattern test and v1 commands alive. The following assignments are proposals to freeze only after the software reference passes.

| Operation | Proposed layout | Required behavior |
| --- | --- | --- |
| Texture word | Extend `0x1000` destination to 0–1023 under v2 | Legacy addressing continues to select page 0. Check upper bits. |
| Material palette word | New `0x3100`, slot 0–127, RGB565, zero | Update only during resource transfers. Keep legacy palette writes independent. |
| Material state | New `0x7000`, page and ramp bank, starting light, signed light step | Reset at each packet. Latch on each subsequent material span until replaced or reset. Reject invalid combinations. |
| Material span | Reuse indexed UV span plus the v2 material state | Preserve coverage, cutout, depth slope, blend and write-mask rules. Existing spans stay valid. |
| Tagged row | Reserve a new header flag alongside store-IDs | Explicitly distinguish v1 and material tags. Previous-row return format is independent of the current draw. |

The CPU owns an immutable resource set for the submitted frame. Key entries by asset ID, mip level, palette version and physical slot. Build a deterministic list from the visible sectors, pin the road and resolve conflicts before encoding. Reuse unchanged pages across frames. Upload dirty pages in the gap between completed frames, outside the panel row count. The current presenter sends four full packets for its single tile every frame. Replace this behavior for v2. At 60 MHz a 648-byte packet takes 86.4 µs on the wire. Four packets for a page cost 0.346 ms before software overhead. Target at most one page replacement per normal frame. Preload the full starting set at the grid.

Keep the existing ACK chain across uploads, including a check of the final upload before accepting any affected pixels. Commit the CPU cache tag only after success. Invalidate affected pages and reupload after a truncated transfer, clock change, GPU reconfiguration, game switch, comparison replay or uncertain state. If an update is interrupted, restart from a known frame boundary. Do not mix palette generations in flight.

## 3. Combine texture, light and indexed returns

### 3.1 Material tokens

Today [index_wire.h](../../firmware/src/gpu/index_wire.h) maps a returned byte to a command color and a half-bright bit. True texture sampling, gradients and blending force RGB565. Preserve this v1 behavior for legacy scenes. For v2 material rows, try the following disjoint encoding.

| Returned byte | Interpretation |
| --- | --- |
| 0x00–0x4E | Flat color from its command tuple, slots 0–78 |
| 0x4F–0x7F | Reserved for future use, reject in the reference checker |
| 0x80–0xFF | `1 rrr tttt` selects one of eight prelit ramps and one of sixteen texels |

A ramp is sixteen RGB565 colors for a material under one light condition. The shading capacity is **eight ramps total per bound set**. First test four material families with two light levels each, then two families with four levels each. Pages may share ramps. Provide distinct palettes for daytime, dusk and tunnel sections. Use the same CPU-generated 128-entry table for both the MCU lookup and the FPGA RGB path. Try distributed RAM for this 256-byte table and measure the mux delay. If timing fails, keep material tokens on opaque rows and use a reduced, explicitly tested base-palette RGB path for mixed effects. Require parity with the software reference for the selected mode.

The three rotating CPU palettes must retain the exact mapping for the queued LCD row, returning row and new row. Populate the fixed material half only when a palette changes. The row encoder fills the flat half. Use full RGB565 when a legacy half-bright mask, unrestricted RGB gradient or blended effect cannot be encoded exactly. A cutout that simply rejects texel zero can stay tagged. Do not lose the old ghost blend or silently approximate a blend through a stale token.

### 3.2 Lighting and scheduling

1. Start with constant light per span and palette-based fog. Verify a textured road and a depth-tested car in the same row.
2. Add scalar vertex lighting. Bake ambient occlusion into model vertices offline. Evaluate directional light, fog and tunnel factors once per visible vertex. Interpolate one clamped fixed-point intensity across each span. Quantize to legal ramps within the family. Compare two-level ordered dithering against four levels and reject visible crawling. Keep true Gouraud RGB for selected untextured panels.
3. Budget material state once per run of compatible spans. Reuse UV and depth state only with identical semantics. Update the scheduler's `used` and `ready` calculations whenever pipeline latency changes. A four-word tuple provides 64 SCLK cycles. Reserve the drain tuple on both packet lengths.
4. Preserve late RGB fallback. For a tagged prior row use a short transfer only if **both** counters for the new row fit 156 words. Otherwise use the full-length tagged return. A prior RGB row always needs the full transfer. Model resource transfers, final drain, skipped scanlines and palette rotation explicitly.
5. On a timing failure first pipeline the palette read or simplify the light quantizer. Rerun hazard tests for adjacent spans, depth ties and last-pixel writes after every latency change. Keep the 66 MHz constraint and inspect the critical path. Do not raise SPI clocks to recover FPS.

At 60 MHz a completely full 241-packet frame costs 156,168 bytes or 20.82 ms on the wire. The measured start-grid run averaged about 84,553 bytes or 11.27 ms. A return to full rows everywhere could consume 9.55 ms more wire time there. CPU encoding and DMA overlap. Use wall-clock timestamps to measure the overlap. Target ≤120 KiB per typical race frame including uploads and report the worst case separately.

## 4. Protect performance before adding art

### 4.1 Admission, visibility and level of detail

The tightest constraint is often a single horizontal row. The existing [opaque compactor](../../firmware/src/gpu/raster.c) accepts simple constant-depth spans. It cannot safely discard state-dependent textured draws. Do not rely on it to rescue dense material rows.

- Build a cheap projected bounds pass over visible objects. Accumulate primitive, active-row, translucent and estimated word costs in vertical bands. Calibrate estimates against row histograms. Merge adjacent equivalent road spans and back-face cull closed models before submission.
- Reserve space in order for the clear, road, lane boundaries, all visible cars, hazard cues, ghost and HUD. Budget the remaining space for landmarks, distant geometry and effects. First remove hidden geometry, then select cheaper complete objects. Preserve occlusion and collision cues.
- Add a scratch row builder with deterministic retry before DMA submission. Separate active-list advancement from pure row emission so a retry never advances twice. On pressure, discard the unsubmitted scratch packet, emit the protected core with cheaper materials, then verify both counters. No partially encoded primitives, stale registers or out-of-order state. Count every downgrade. A core overflow fails the build's stress tests.
- Measure quality over a rolling window. Keep the existing fast reduction and slow recovery concept. Step down after persistent misses or queue pressure. Restore one level after 3.5 s below 29.5 ms with adequate headroom. Add distance hysteresis and preserve the player mesh, lane markings and native HUD at every level. Never change the user's 240/192/120 row preference automatically.
- Run the simulation and controller logic at the existing 10 ms ticks. Keep rendering uncapped for benchmarking. If fast scenes show uneven motion, evaluate optional 30 FPS presentation pacing with absolute deadlines and fractional remainder. Continue servicing input, USB, sound and the watchdog between deadlines. Do not claim panel synchronization without scanout evidence.

### 4.2 Flash, RAM and asset production

| Incremental allocation | KiB | Contents |
| --- | ---: | --- |
| Renderer, FPGA growth, instrumentation | 36 | New shader, scheduling and packet handling |
| Material textures | 80 | Up to 128 base 32² tiles at 4 bpp plus 16 KiB for selected smaller mips, ramps and metadata |
| Vehicle assets | 36 | Three body families, wheels, material groups and prebuilt LODs |
| Environment geometry and placement | 60 | Modular props, terrain, sector tables and baked lighting |
| Panoramas | 32 | Two 512 × 56 four-bit backdrops plus palette and layer data |
| Effects | 12 | Smoke, dust, skid strips and light masks |
| HUD and presentation | 16 | Instrument graphics, labels and vehicle thumbnails |
| Sound | 15 | Optional procedural engine layers, surface cues and short effects |
| **Total growth** | **287** | **Projected 414,920 bytes including the current image** |

These allocations leave 31,544 bytes free. Enforce the total limit on the sealed package. Rebalance after measuring the packed FPGA. Do not allocate an additional flash partition or change the ARC3 manager. No runtime asset reads from the recovery cache.

- Add an offline asset compiler under `scripts/` with sources in `assets/racer/`. Accept original indexed PNG art and triangulated meshes with documented axes and scale. Produce deterministic packed C data, stable IDs, bounding volumes and a manifest of dimensions, checksums, palette usage, bytes and estimated drawing cost. Put generated files under the build directory. Use the same pack for the PC preview and device.
- Store two texels per byte, reserve transparent index zero only on cutouts, and generate selected 16² and 8² levels offline. Pack small tiles into 32² pages with explicit local UV clamps or gutters. Preserve seam continuity, road direction and contrast after RGB565 conversion. Reject invalid indices, overlapping subtiles, overflow and out-of-range mesh references.
- Use quantized local positions, indexed triangles, shared UVs, compact normals, per-vertex occlusion and material ranges. Precompute simplified silhouettes and per-sector visibility. Transform each shared vertex once. Keep only the current working set in RAM.
- Initially reserve 4 KiB for page staging and palettes, 6 KiB for transformed vertices, 4 KiB for sector and LOD state, 4 KiB for row scratch and diagnostics, 4 KiB for effects and 2 KiB for audio. Reuse mutually exclusive buffers only after proving their lifetimes. Avoid a full framebuffer and heap allocation during a frame.
- Inspect the link map after each step. The current text plus linked data is near the end of the fast flash window at 0x08020000. Place hot encoder, SPI, DMA and audio code first. Put bulk art in cold sections and stage frequently reused tables. Measure the same race with a release-size pack early to catch flash-placement regressions. Track the FreeRTOS task high-water marks and interrupt stack separately from the linker gap.

## 5. Build the racer in playable increments

### A. The road and the first vertical slice

**Touch** [track.inc](../../firmware/src/gpu/track.inc), [mesh.inc](../../firmware/src/gpu/mesh.inc), [raster.c](../../firmware/src/gpu/raster.c), the PC preview and the new asset compiler.

Keep the projected cross sections. Store fractional distance, center and half-width per visible row to prevent the current integer distance from stepping texture coordinates. For a level cross section compute U from normalized lateral position, V from accumulated world distance, and advance U across the clipped span. Compensate for clipping at the left screen edge and wrap smoothly at 1,480 m. Handle banked faces separately with projected strips and perspective-aware segments.

Replace the flat asphalt bands first. Add worn lane paint, repaired seams, rubber tracks, start-grid paint, kerbs, gravel and a darker tunnel surface. Choose a lower mip from the projected footprint. Fade high-frequency detail near the horizon. Keep paint readable when the road narrows to a few pixels. Add low-contrast reflected light along Night Run's kerbs using prelit road ramps.

**Exit test** — Capture both tracks at rest, slow roll and top speed. Compare identical ticks at the tunnel entrance, exit, lap seam, crest and grid. Require stable UVs, no white seams or floating road edges, and a passing native 30 FPS proof before expanding the asset library.

### B. Cars, shadows and camera

**Touch** [coupe.inc](../../firmware/src/gpu/coupe.inc), [race.c](../../firmware/src/gpu/race.c), [ghost.inc](../../firmware/src/gpu/ghost.inc) and new vehicle asset tables.

- Build an original fastback, compact rally hatch and wedge-shaped sports coupe. Start with one fastback. Reuse wheel and underbody components. Choose liveries and numbers independently of shape. Keep physics identical for the first release.
- Prioritize what the camera sees. Give each rear silhouette distinct lamps, glass, wheel arches, exhaust and spoiler. Use projected pixel size for LOD, with about 15% hysteresis. Start at 220–260 visible player triangles, 90–130 per near opponent, 40–65 midrange and 12–24 far. Count actual clipped output and rectangles against the scene limit. Keep the player at the highest useful level. Allow 300 only after the crowded-grid test passes.
- Derive wheel angle from traveled distance, steering from the existing input and pitch/roll from filtered acceleration. Tie suspension to surface height and curbs. Use angularly stable wheel shading at speed. Keep visual animation independent of contact physics.
- Bake ambient occlusion, apply directional light and interpolate paint highlights. Approximate glass reflections with a small horizon lookup by view angle. Add emissive brake lamps, a projected contact shadow clipped to the road and restrained exhaust bursts. Use opaque tint or dither before spending blend bandwidth.
- First keep the existing chase camera for comparisons. Then add damped lateral follow, pitch over elevation, subtle speed-dependent field of view and restrained impact motion. Keep the horizon readable and the next bend visible. Disable camera shake for repeatable test captures.

**Exit test** — Inspect all cars in a close pass, at maximum yaw, on a hill, in the tunnel and overlapping a ghost. Use the crowded formation runner before accepting each mesh. No missing wheels, depth fighting, disconnected shadows or disruptive LOD changes.

### C. Track sectors and world geometry

Keep the two original 1,480 m loops, checkpoints and timings. Split each into 20 m authoring sectors with deterministic placement, near/far bounds and palette sets. Bake adjacent sector lists and preload based on current speed and distance to the boundary. Reuse roadside modules. Use occlusion by crests and tunnel walls to avoid submitting distant scenery. Prevent objects behind bends from bleeding through the road.

| Feature | Night Run | Red Mesa |
| --- | --- | --- |
| Distant | Layered skyline, moon or sunset, window lights | Layered mesas, warm haze and distant ridges |
| Midrange | Elevated road, bridge spans, neon districts | Canyon walls, arches, bridge over a dry wash |
| Near | Lamps, concrete rails, tunnel panels and signs | Cacti, scrub, gravel shoulders, posts and chevrons |
| Motion cue | Pools of light and tinted road streaks | Directional dust and shadows across the road |

Use a scrolling panorama strip for far detail. Avoid submitting a separate span per source pixel. Compare a CPU scanline background composition path with an FPGA tiled horizon and choose the lower measured cost. For CPU composition, identify the background with a dedicated clear tuple before expanding indices so nearer objects always win. Provide a matched RGB fallback on mixed rows.

Add banking with a shared road-local coordinate frame for asphalt, kerbs, rails, shadows and vehicles. Keep gameplay collision coordinates in the same lateral and distance units. Translate decorative intersections into overpasses with clear height separation. Validate lap wrap, near-plane clipping, tunnel roof and bridges before increasing draw distance.

**Exit test** — Each track should be identifiable from three different locations with the HUD hidden. No abrupt panorama wrap, disappearing foreground barriers, scenery cutting through cars or sudden palette swaps.

### D. Lighting, atmosphere and motion effects

Compute light, fog color and exposure from track sector, tunnel coverage and camera distance. Blend between keyframes over a fixed world distance. Use precomputed ramps for asphalt and walls, Gouraud shading for car paint, and a small material mask for sun-facing rock. Apply fog consistently to vehicles and props. Quantize slowly enough to prevent flicker.

Add a bounded effect pool with recycled storage, starting at 24 particles and 16 paired skid segments. Emit smoke under slip, dust off asphalt and sparks on contact. Anchor marks to track coordinates, fade by age and skip subpixel effects. Keep independent deterministic random streams for visuals and simulation. Cull distant effects first under pressure. Simulate wet-road highlights with stretched, tinted roadside colors. Exclude a second full-scene reflection pass.

**Exit test** — Drive a pack through the tunnel while braking, then collide on a dusty bend. Check readability, ghost transparency, audio continuity, row pressure and the worst 1% of frames.

### E. Presentation, controls and sound

Replace the linear speed bar with a compact instrument cluster, clear digits, tachometer, gear indication, position, lap, timing split and a short route preview. Keep the road center open, preserve the current native HUD bands during the first pass, and check contrast against both environments. Put the FPS counter behind its existing toggle.

Add a rotating vehicle selection scene using the same mesh and materials, course previews, a skippable starting camera and a finish flyby. Preserve quick restart, mute, guide, Time Trial and detail controls. Keep the old fixed camera accessible for regression captures. Avoid blocking waits during camera transitions.

Extend the existing 8 kHz mixer with speed-dependent engine layers, road noise, tire slip, impact and tunnel coloration. Match the available piezo bandwidth by listening on the device. Keep the timer interrupt a bounded sample consumer. Missed audio samples and clipping are separate acceptance metrics. No music is required.

## 6. Verification and delivery sequence

### Test pyramid

1. **Host tests.** Build a scalar RGB reference and material-token reference from the same semantic inputs. Compare all legal texel and ramp values, light endpoints, signed UV increments, out-of-bounds inputs, perspective seams, clipped spans, transparent index zero, equal depths, near/far transitions and HUD overlap. Assert that an out-of-budget retry cannot mutate committed state.
2. **RTL and transport.** Extend `fpga/tb/tb_gpu_span.v`, `tb_gpu_test.v`, `tb_gpu_trace.v` and `gpu_replay.cpp`. Exercise all four page boundaries, adjacent spans, CRC failures, partial packets, reset mid-upload, invalid opcodes, missing ACKs, 156/160 and 316/320 boundaries, interleaved tagged and RGB rows, bank parity, scanline duplication and the final drain. Compare every accepted pixel with the reference. Require zero unexplained differences.
3. **Target replay.** Extend `scripts/gpu_target.sh`, `test_gpu_target.py` and `gpu_replay.sh` for the managed ELF, sealed header and v2 resources. Compare host C, actual ARM packet capture, RTL and Windows preview using the same fixed cameras and inputs. Compare gameplay state independently of rendering. Run the existing address, undefined-behavior and float-cast overflow sanitizers.
4. **Stress and profiling.** Repeat the 8,880 crowded grid poses and 100,000 close formations. Add 10,000 camera, elevation, LOD, lighting and texture-boundary cases with reproducible seeds. Record the worst inputs as permanent fixtures. Recheck Beacon Isle, the original cube, both rates of the island renderer and all race row modes. Compare at 20, 30, 40, 50 and 60 simulated presentation rates. Lap results and time-trial recording must remain deterministic.
5. **Device checks.** Start with the existing RAM patterns and comparison modes. Verify a v2 diagnostic checkerboard with four distinct tile corners, overlapping lit surfaces, a moving car and a blended ghost. Then run the 14 baseline presets plus the new difficult scenes. Take timing runs without screenshot traffic. Separately test USB, audio, injected controls, the physical key combinations and visible panel behavior.
6. **Continuous races.** The current USB pilot disables indexing to stay within its 4,096 interval buffer. Add a v2 pilot that keeps production indexing and quality enabled. Collect online histograms, cumulative counters, late-frame counts and a bounded worst-frame trace. Preserve the existing pilot for historical comparison. Exercise sound through the normal game path. Run both complete courses and a ghost lap. Report elapsed time, frame count, p50/p95/p99/worst, 1 s FPS minima, queue peaks, transfer mix, input latency, audio underruns and any quality changes.
7. **Release.** Run the ARC3 host protocol and rollback tests on the final sealed image. Confirm target, stack, role, flash and SRAM assertions. Keep a known-good v1 package. With installation authorized, deploy via the existing manager, check the v2 capability and trial pattern, compare running CRC with the package, reboot normally and verify the good generation. Do not modify manager, caches outside the assigned Arcade regions, bootloader or settings. Perform a mixed-session soak across launcher, racer and Beacon Isle. Record results with the build hash and clean up superseded local artifacts.

### Commit-sized milestones

| Order | Deliverable | Gate to proceed |
| --- | --- | --- |
| 1 | Baseline captures, v2 specification, profiling and scalar model | Repeatable old scenes and explicit numerical limits |
| 2 | Texture memory and resource protocol | Verified map, ACK recovery and four-page or measured reduced bank |
| 3 | Tagged lighting, RGB equivalence and DMA presentation | Reference, RTL and ARM comparisons pass at the routed clock |
| 4 | Asset packer, row admission and tunnel proof | Native 30 FPS with four cars and stable textured asphalt |
| 5 | Vehicle meshes, lighting and chase camera | Crowded formations and ghost races pass |
| 6 | Sector system, both environments, panorama and banking | Complete courses pass with no missing mandatory geometry |
| 7 | Atmosphere, effects, HUD, vehicle presentation and audio | Worst combined scenes pass with sound enabled |
| 8 | Full-run profiling, governor tuning, soak and release documentation | All release gates verified on hardware |

**Decision if the target slips.** Use the captured worst row and frame to choose the fix. For excess commands, merge road layers and simplify occluded geometry. For SPI pressure, improve token coverage and reduce page churn. For CPU pressure, cache transformed vertices, light ramps and sector data. For FPGA timing pressure, reduce palette multiplexing or add a scheduled stage. For flash pressure, remove redundant art variants first. Preserve native road clarity, the player silhouette, timing and controls.

**First review package.** Show the same tunnel exit and daytime grid before and after the proof, with a timed replay, the busiest row decoded into commands, timing percentiles, routed resource table and remaining flash/RAM. Approve the material and visibility design against those results before expanding production art.
