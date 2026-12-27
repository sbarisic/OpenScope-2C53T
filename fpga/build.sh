#!/bin/bash
# Build the scope design: simulate, synthesise, place and route, pack.
# Outputs: out/scope.fs and out/streaming.fs, 115,638 bytes each.
# The three simulations (several minutes) run beside the build and gate it: a
# failing test leaves no bitstream.
set -euo pipefail
cd "$(dirname "$0")"; F=$PWD; T=$F/.toolchain; B=$T/oss-cad-suite/bin
PY=$T/venv/bin/python; NP=$T/nextpnr/build/nextpnr-himbaechel
STOCK=out/stock.fs
instrument=""
if [[ ${1:-} == --gen ]]; then instrument=-DGEN_EDGE; fi
[ -x "$NP" ] && [ -x "$B/yosys" ] || { echo "run ./setup.sh first"; exit 1; }
export PYTHONHASHSEED=0      # same inputs, same bitstream
mkdir -p out
if [[ ${1:-} != --sdr && ${1:-} != --can ]]; then
rm -f out/streaming.fs
if [[ ${1:-} != --stream-only ]]; then rm -f out/scope.fs out/packed.fs; fi
fi
trap 'kill $(jobs -p) 2>/dev/null || true' EXIT

# Apicula wants one line per frame; this also proves our model of the file
# format, by re-emitting stock byte for byte.
"$PY" tools/stockshape.py --selftest ../fpga_bitstream/scope_bitstream_2c53t_v120.fs
"$PY" tools/stockshape.py ../fpga_bitstream/scope_bitstream_2c53t_v120.fs $STOCK

sim() {   # name, vvp argument, iverilog arguments
    local n=$1 a=$2; shift 2
    "$B/iverilog" -g2012 -DSIM_BEHAV $instrument "$@" -o "out/$n.vvp" tb/tb_cap3_top.v tb/sim_rpll.v rtl/cap3_top.v \
        && "$B/vvp" -n "out/$n.vvp" $a > "out/$n.log" && grep -q '^PASS' "out/$n.log"
}
if [[ ${1:-} != --sdr && ${1:-} != --can ]]; then
"$B/iverilog" -g2012 -s tb_counter -o out/counter.vvp tb/tb_counter.v rtl/cap3_top.v
"$B/vvp" -n out/counter.vvp > out/counter.log
grep -q '^PASS counter' out/counter.log
"$B/iverilog" -g2012 -s tb_gen -o out/gen.vvp tb/tb_gen.v rtl/cap3_top.v
"$B/vvp" -n out/gen.vvp > out/gen.log
grep -q '^PASS gen' out/gen.log
# Check real stream framing, bank lifetime and loss accounting independently.
"$B/iverilog" -g2012 -DSIM_BEHAV $instrument -s tb_stream -o out/stream.vvp tb/tb_stream.v tb/sim_rpll.v rtl/cap3_top.v
"$B/vvp" -n out/stream.vvp +nofast > out/stream.log
grep -q '^PASS stream' out/stream.log
fi
# Both images use the same device, routing constraints and stock PLL.
build_image() {
local dir=$1 defines=$2 seed=$3 top=${4:-cap3_top}
local extra=""
if [[ $top == sdr_top ]]; then extra=-nodsp; fi
# The tiny CAN metadata RAM lost tag bit 4 on the bench. Keep both
# headers in flops and the two payload planes in dual-port block RAM.
if [[ $top == can_top ]]; then extra=-nolutram; fi
mkdir -p "$dir"
# -noalu: the carry-chain build simulates correctly but answers SPI with a
# constant on the real chip. Cause unknown; see README.md, "Open questions".
# -nowidelut: without it the mapper spends hundreds of LUTs feeding wide muxes:
# 1824 LUTs against 1099 when measured on 2026-12-18, and slower.
"$B/yosys" -q -p "read_verilog $defines rtl/$top.v; synth_gowin $extra -top $top -noalu -nowidelut -json $dir/synth.json"
if [[ $top == can_top ]]; then "$PY" tools/place_can.py "$dir/synth.json"; fi
NEXTPNR_GOWIN_NO_SEGMENTS=1 NEXTPNR_GOWIN_PLL_SPINES="TRPLL0CLK1:SPINE18,SPINE26;TRPLL0CLK2:SPINE21,SPINE29" \
"$NP" --device GW1N-UV1P5QN48XFC7/I6 --vopt family=GW1N-2 --vopt sspi_as_gpio --vopt cst=cap3.cst --sdc clocks.sdc --seed "$seed" --timing-allow-fail --detailed-timing-report \
    --json $dir/synth.json --write $dir/pnr.json --report $dir/report.json > $dir/pnr.log 2>&1 || { tail -20 $dir/pnr.log; exit 1; }
"$PY" tools/check_timing.py $dir/pnr.json $dir/report.json "$top"
"$PY" tools/stock_pll.py inject "$STOCK" $dir/pnr.json
GOWIN_PACK_STOCK_TIES=$STOCK GOWIN_PACK_STOCK_CFG=1 "$PY" -m apycula.gowin_pack -d GW1N-2 \
    --sspi_as_gpio --mspi_as_gpio --allow_pinless_io -o $dir/packed.fs $dir/pnr.json > $dir/pack.log 2>&1 || { tail -20 $dir/pack.log; exit 1; }
"$PY" tools/stock_pll.py verify "$STOCK" $dir/packed.fs
}

if [[ ${1:-} == --can ]]; then
    rm -f out/can.fs
    "$B/iverilog" -g2012 -DSIM_BEHAV -s tb_can -o out/can.vvp tb/tb_can.v rtl/can_top.v
    "$B/vvp" -n out/can.vvp >out/can.log || { cat out/can.log; exit 1; }
    grep -q '^PASS can' out/can.log
    build_image out/can "" "${CAN_SEED:-3}" can_top
    "$PY" tools/stockshape.py out/can/packed.fs out/can.fs
    exit
fi
if [[ ${1:-} == --sdr ]]; then
    rm -f out/sdr.fs
    "$B/iverilog" -g2012 -DSIM_BEHAV -s tb_sdr -o out/sdr.vvp tb/tb_sdr.v rtl/sdr_top.v
    "$B/vvp" -n out/sdr.vvp >out/sdr.log
    grep -q '^PASS sdr' out/sdr.log
    "$PY" tools/check_sdr.py out/sdr.log
    build_image out/sdr "" "${SDR_SEED:-3}" sdr_top
    "$PY" tools/stockshape.py out/sdr/packed.fs out/sdr.fs
    exit 0
fi
build_stream() {
    local dir=out/streaming
    mkdir -p "$dir"
    "$B/iverilog" -g2012 -DSIM_BEHAV -DSTREAM_BITMAP -s tb_stream -o "$dir/test.vvp" tb/tb_stream.v tb/sim_rpll.v rtl/cap3_top.v
    "$B/vvp" -n "$dir/test.vvp" +nofast > "$dir/test.log"
    grep -q '^PASS stream' "$dir/test.log"
    build_image "$dir" -DSTREAM_BITMAP 13
    "$PY" tools/stockshape.py "$dir/packed.fs" out/streaming.fs
    sha256sum out/streaming.fs
}
if [[ ${1:-} == --stream-only ]]; then
    build_stream
    exit 0
fi
sim tb +nofast & T1=$!
sim tb_hold "+holdonly +nofast" -Ptb.HOLD=4950000 & T2=$!      # the real 198 ms hold
sim tb_fast +fastonly & T3=$!

build_image out "$instrument" "${INSTRUMENT_SEED:-3}"
wait $T1 || { echo "simulation failed"; tail -20 out/tb.log; exit 1; }
wait $T2 || { echo "hold simulation failed"; tail -20 out/tb_hold.log; exit 1; }
wait $T3 || { echo "speed simulation failed"; tail -20 out/tb_fast.log; exit 1; }
"$PY" tools/stockshape.py out/packed.fs out/scope.fs
echo "simulations passed; built out/scope.fs"
sha256sum out/scope.fs
build_stream
