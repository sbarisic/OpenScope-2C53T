#!/bin/bash
# Keep the normal FPGA database intact. The pinned arch generator mislabels
# port B on true dual-port RAM, dropping its timing arcs from the report.
set -euo pipefail
cd "$(dirname "$0")"
T=${FPGA_TOOLCHAIN:-$PWD/.toolchain}
B=$T/oss-cad-suite/bin
N=$T/nextpnr
NP=$N/build/nextpnr-himbaechel
G=$N/himbaechel/uarch/gowin
PY=$T/venv/bin/python
export PYTHONHASHSEED=0
O=$PWD/out/link
mkdir -p "$O"
v=rtl/doom_gpu/doom_link.v
"$B/iverilog" -g2012 -DSIM_BEHAV -s tb -o "$O/sim" "$v" tb/tb_doom_link.v
"$B/vvp" -n "$O/sim" > "$O/sim.log" &
sim=$!
cp "$G/constids.inc" "$O/"
patch -s -o "$O/gen.py" "$G/gowin_arch_gen.py" <patches/doom-dpb.patch
PYTHONPATH="$N/himbaechel:$G" "$PY" "$O/gen.py" -d GW1N-2 -o "$O/db.bba" >"$O/db.log"
"$N/build/bba/bbasm" --le "$O/db.bba" "$O/db.bin"
grep -E '"(sclk|so|si|csn|osc)"' cap3.cst >"$O/link.cst"
"$PY" tools/stockshape.py ../fpga_bitstream/scope_bitstream_2c53t_v120.fs "$O/stock.fs"
for rate in 25 100; do
    d=$O/$rate
    mkdir -p "$d"
    defs=
    seed=3
    head -3 clocks.sdc >"$d/link.sdc"
    if [ "$rate" = 100 ]; then
        defs=-DPLL100
        # Select for MOSI input placement as well as register timing.
        # Seed 75 met core timing but failed the board's 60 MHz probe.
        seed=4
        echo 'create_clock -period 9.0 [get_pins u_pll/CLKOUTD]' >>"$d/link.sdc"
        export NEXTPNR_GOWIN_PLL_SPINES="TRPLL0CLK1:SPINE18,SPINE26;TRPLL0CLK2:SPINE21,SPINE29"
    fi
    "$B/yosys" -q -p "read_verilog $defs -sv $v; synth_gowin -top doom_link -noalu -nowidelut -json $d/synth.json"
    NEXTPNR_GOWIN_NO_SEGMENTS=1 "$NP" --chipdb "$O/db.bin" --device GW1N-UV1P5QN48XFC7/I6 \
      --vopt family=GW1N-2 --vopt sspi_as_gpio --vopt cst="$O/link.cst" --sdc "$d/link.sdc" \
      --freq 66 --seed "$seed" --timing-allow-fail --detailed-timing-report --json "$d/synth.json" \
      --write "$d/pnr.json" --report "$d/report.json" >"$d/pnr.log" 2>&1
    "$PY" tools/check_timing.py "$d/pnr.json" "$d/report.json" "$rate"
    if [ "$rate" = 100 ]; then "$PY" tools/doom_clock.py inject "$O/stock.fs" "$d/pnr.json"; fi
    GOWIN_PACK_STOCK_TIES=$O/stock.fs GOWIN_PACK_STOCK_CFG=1 "$PY" -m apycula.gowin_pack -d GW1N-2 \
      --sspi_as_gpio --mspi_as_gpio --allow_pinless_io -o "$d/packed.fs" "$d/pnr.json" >"$d/pack.log" 2>&1
    if [ "$rate" = 100 ]; then "$PY" tools/doom_clock.py verify "$O/stock.fs" "$d/packed.fs"; fi
    "$PY" tools/stockshape.py "$d/packed.fs" "$d/gpu.fs"
    python3 tools/doom_pack.py "$d/gpu.fs" "$d/image.h"
done
wait "$sim"
grep '^PASS' "$O/sim.log"
sed 's/gpu_image/gpu_slow/g;s/GPU_IMAGE/GPU_SLOW/g' "$O/25/image.h" >"$O/doom_image.h"
cat "$O/100/image.h" >>"$O/doom_image.h"
