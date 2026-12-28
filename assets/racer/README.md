# Ridge Run and circuit assets

## GPU 2.2 rally car

The [WMB 60E](../../firmware/src/gpu/sedan.inc) uses four 64 × 32 RGB565 maps for the bonnet and boot, glass, wheel and side windows. Three 128 × 64 maps cover the doors, nose and tail. The seven maps use 64 KiB in MCU flash. Edit `coachwork` and `sedan` in the [asset compiler](../../scripts/gpu_art.py) and regenerate the header. Each curved panel uses a rectangle of the same map so features can span panel edges. The [scanline compositor](../../firmware/src/gpu/hero.inc) draws the car after the indexed FPGA transfer. See the [rendered views and measurements](../../docs/gpu/gpu-2.2-results.md).

## Building assets

Run `python scripts/gpu_art.py` from the repository root to generate `firmware/build/arcade/gpu_road_art.inc` and its JSON manifest. Run with `--check` to verify both. The managed package, preview and host replay generate their own copies from the same source. Only source art belongs here. The generator uses Python 3 and fixed random seeds. It emits little-endian word hashes, dimensions, palette sizes, mesh bounds and drawing cost.

## Circuit materials

The default art comes from [gpu_art.py](../../scripts/gpu_art.py). For custom tiles, pass `--tiles DIRECTORY --out PATH` with Pillow installed. Supply twelve 32 × 32 indexed PNGs named `0-0.png` through `2-3.png`. The loader accepts four pages per course and regenerates page 1 from page 0. The first number selects the course and the second the page. Store brightness in indices 0 through 15. The game applies its own RGB565 ramps. The near asphalt wraps along V every eight metres. Page 1 is a less detailed version for distant road. Pages 2 and 3 supply shoulder detail. Keep the two road edges and the V seam aligned. Zero is opaque unless the span requests a cutout.

Use `--mips --out firmware/build/gpu-art/review.inc` for offline 16 × 16 and 8 × 8 mip pages. Each course produces two 512-byte binary pages. The manifest contains inclusive UV limits for each sub-tile. These filters average brightness indices on opaque surfaces. GPU 2.1 always bakes the asphalt mip levels into page 1 at (0,0) and (16,0). The hardware wraps each tile independently. A second version of page 3 changes the verge texture every 160 metres.

The circuit player car uses 15 RGB565 maps in MCU flash. Four maps per livery cover the top, side, front and rear. The remaining three supply glass, wheels and reflections. Each map occupies 4,096 bytes. The wheel uses zero as a transparency key. [The scanline compositor](../../firmware/src/gpu/hero.inc) projects the panels, rotates wheel UVs and shades each row before LCD DMA.

## Mesh and placement

[chevron.mesh](chevron.mesh) uses a restricted triangulated OBJ syntax. Coordinates are metres, X right, Y up, Z forward. The origin is at the base of the sign. Use `v x y z`, `usemtl metal`, `usemtl panel`, `usemtl reflector` and `f i j k` with one-based positive vertex indices. The compiler quantizes to centimetres. A prop allows 32 vertices and 16 triangles, within ±32 m on X/Y and ±2 m on Z. Faces are double-sided and their material sets the depth layer.

Each course uses 74 stations spaced 20 m apart. The signed bend list in the compiler places and mirrors the same mesh on the outside of each marked curve. All station data lives in flash. A frame draws visible signs within 40 m and projects each vertex once. The rival cars use their own cross sections in [coupe.inc](../../firmware/src/gpu/coupe.inc).
