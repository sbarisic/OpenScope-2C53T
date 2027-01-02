#!/usr/bin/env bash
# Build the isolated RS3 Instrument replacement. Never modify production RTL or the shared packer.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
export PYTHONHASHSEED=0
T=$(realpath "${TOOLCHAIN:-$root/fpga/.toolchain}")
B=$T/oss-cad-suite/bin
PY=$T/venv/bin/python
NP=$T/nextpnr/build/nextpnr-himbaechel
work=$(mktemp -d "${1:?pass an existing output directory}/pads.XXXXXXXX")
echo "Building in $work"
cp -r "$root/fpga"/{rtl,tb,tools,cap3.cst,clocks.sdc,build.sh} "$work/"
cd "$work"
mkdir out
STOCK=out/stock.fs
"$PY" tools/stockshape.py "$root/fpga_bitstream/scope_bitstream_2c53t_v120.fs" "$STOCK"
testbench="$here/padtest.v"
export PAD_RATE=0 WIRELESS=0
top=cap3_top
sim_args=+nofast
seed=${INSTRUMENT_SEED:-3}
if [[ ${2:-} = rate ]]; then
    export PAD_RATE=1
    seed=${INSTRUMENT_SEED:-1}
    testbench="$here/rate/rate_tb.v"
elif [[ ${2:-} = wireless ]]; then
    export PAD_RATE=3 WIRELESS=1
    seed=${INSTRUMENT_SEED:-21}
    top=sdr_top
    testbench="$here/wireless/tb.v"
elif [[ ${2:-} = triple ]]; then
    export PAD_RATE=3
    sim_args=+master
    seed=${INSTRUMENT_SEED:-1}
    testbench="$here/triple/triple_tb.v"
elif [[ ${2:-} = i2s ]]; then
    export PAD_RATE=2
    sim_args=+master
    seed=${INSTRUMENT_SEED:-1}
    testbench="$here/i2s/master_tb.v"
fi
python3 "$here/prepare.py" "$T/apicula/apycula/gowin_pack.py"
"$B/iverilog" -g2012 -DSIM_BEHAV -DGEN_EDGE -s padtest -o out/test.vvp "$testbench" tb/sim_rpll.v "rtl/$top.v"
"$B/vvp" -n out/test.vvp "$sim_args" | tee out/test.log
grep -q '^PASS ' out/test.log
# Reuse the repository's entire synthesis, timing, PLL and packing procedure.
sed -n '/^build_image() {/,/^}/p' build.sh | tr -d '\r' | sed 's/--sspi_as_gpio --mspi_as_gpio/--jtag_as_gpio --sspi_as_gpio --mspi_as_gpio/' > image.sh
source image.sh
build_image out -DGEN_EDGE "$seed" "$top"
GOWIN_PACK_STOCK_TIES=$STOCK GOWIN_PACK_STOCK_CFG=1 "$PY" pack_test.py -d GW1N-2 --sspi_as_gpio --mspi_as_gpio --allow_pinless_io --jtag_as_gpio -o out/pads.fs out/pnr.json >out/pads.log 2>&1 || { tail out/pads.log; exit 1; }
"$PY" tools/stock_pll.py verify "$STOCK" out/pads.fs
"$PY" tools/stockshape.py out/pads.fs out/scope.fs
PYTHONPATH="$root/scripts" "$PY" "$here/verify.py"
sha256sum instrument.rs3
