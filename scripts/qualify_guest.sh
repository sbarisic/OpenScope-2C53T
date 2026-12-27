#!/usr/bin/env bash
# Offline only. Run at repository root with the documented guest toolchain.
set -euo pipefail
out=${1:-firmware/build-qualification}
mkdir -p "$out"
arm-none-eabi-gcc --version | head -1
fpga/.toolchain/oss-cad-suite/bin/yosys -V
fpga/.toolchain/nextpnr/build/nextpnr-himbaechel --version
if [[ ${REUSE_FPGA:-0} != 1 ]]; then bash fpga/build.sh > "$out/rtl.log" 2>&1; fi
sha256sum fpga/out/{scope,streaming}.fs
for raw in 0 1; do
    dir=firmware/build-backports
    if [[ $raw == 1 ]]; then dir+=-raw; fi
    make -C firmware -j8 -B guest-backports RAW_FPGA=$raw > "$out/$raw.log" 2>&1
    python3 scripts/check_backports.py --build "$dir" $(if [[ $raw == 1 ]]; then echo --raw; fi)
    python3 scripts/test_ramfunc_isolated.py --check-bin "$dir/firmware.bin"
    sha256sum "$dir/firmware.bin"
    cp "$dir/firmware.map" "$out/$raw.map"
done
for target in guest-coldtrace guest-coldtrace-meter guest-ownfpga-coldtrace; do
    make -B -C firmware -j1 "$target" BUILD_DIR=build-verify-"$target" > "$out/$target.log" 2>&1
    wc -c firmware/build-verify-"$target"/firmware.bin
done
mapfile -t tests < <(sed -nE 's/^(test-[A-Za-z0-9_-]+):.*/\1/p' firmware/Makefile | sort -u)
make -C firmware -B -j5 BUILD_DIR=build-suite "${tests[@]}" >"$out/tests.log" 2>&1
echo "${#tests[@]} firmware test targets passed"
python3 scripts/test_ch1_response.py
python3 scripts/test_cdc_flash.py
(cd tools/openscope_host && python3 -m unittest discover -s tests)
make -C emulator/web -B -j6 test >"$out/sim.log" 2>&1
tail -4 "$out/sim.log"
if [[ -n ${REFERENCE_ELF:-} ]]; then
    for test in compare_display_fft compare_measurements; do
        python3 "scripts/$test.py" "$REFERENCE_ELF" firmware/build-backports/firmware.elf
    done
else
    echo "Linked Cortex-M4 comparisons skipped (set REFERENCE_ELF)"
fi
