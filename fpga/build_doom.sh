#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
T=${FPGA_TOOLCHAIN:-$PWD/.toolchain}
B=$T/oss-cad-suite/bin
NP=$T/nextpnr/build/nextpnr-himbaechel
PY=$T/venv/bin/python
export PYTHONHASHSEED=0
O=out/doom
mkdir -p "$O"
v=rtl/doom_gpu/doom_gpu.v
"$B/iverilog" -g2012 -DSIM_BEHAV -s tb -o "$O/sim" "$v" tb/tb_doom_gpu.v
"$B/vvp" -n "$O/sim" | tee "$O/sim.log"
grep -q '^PASS' "$O/sim.log"
grep -E '"(sclk|so|si|csn)"' cap3.cst > "$O/gpu.cst"
echo 'create_clock -period 15.1 [get_ports sclk]' > "$O/gpu.sdc"
"$B/yosys" -q -p "read_verilog -sv $v; synth_gowin -top doom_gpu -noalu -nowidelut -json $O/synth.json"
NEXTPNR_GOWIN_NO_SEGMENTS=1 "$NP" --device GW1N-UV1P5QN48XFC7/I6 --vopt family=GW1N-2 \
  --vopt sspi_as_gpio --vopt cst="$O/gpu.cst" --sdc "$O/gpu.sdc" --freq 66 --seed 3 --detailed-timing-report \
  --json "$O/synth.json" --write "$O/pnr.json" --report "$O/report.json" > "$O/pnr.log" 2>&1 || { tail -25 "$O/pnr.log"; exit 1; }
grep -E 'Max frequency|LUT4:|BSRAM' "$O/pnr.log"
"$PY" tools/stockshape.py ../fpga_bitstream/scope_bitstream_2c53t_v120.fs "$O/stock.fs"
GOWIN_PACK_STOCK_TIES=$O/stock.fs GOWIN_PACK_STOCK_CFG=1 "$PY" -m apycula.gowin_pack -d GW1N-2 \
  --sspi_as_gpio --mspi_as_gpio --allow_pinless_io -o "$O/packed.fs" "$O/pnr.json" > "$O/pack.log" 2>&1 || { tail "$O/pack.log"; exit 1; }
"$PY" tools/stockshape.py "$O/packed.fs" "$O/gpu.fs"
python3 tools/doom_pack.py "$O/gpu.fs" "$O/doom_image.h"
