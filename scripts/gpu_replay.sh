#!/usr/bin/env bash
# Cycle-accurate SPI replay. Defaults to a small smoke test.
set -euo pipefail
cd "$(dirname "$0")/.."
G=$PWD/firmware/src/gpu
O=$PWD/fpga/out/gpu/replay
flags=
if [[ ${INDEX_TEST:-1} == 1 && ${CLOCK_TEST:-0} != 1 ]]; then O="$PWD/fpga/out/gpu-index/replay"; flags=-DGPU_INDEX_TEST; fi
if [[ ${1:-} == --capture ]]; then O="$O-target"; fi
B=$(realpath "${FPGA_TOOLCHAIN:-$PWD/fpga/.toolchain}")/oss-cad-suite/bin
mkdir -p "$O"
python3 scripts/gpu_art.py --out "$O/gpu_road_art.inc"
for name in raster race voxel; do
    gcc -I"$G" -I"$O" -O3 -std=c11 -Wall -Wextra -Werror -c "$G/$name.c" -o "$O/$name.o"
done
"$B/verilator" -Wall $flags -DSIM_BEHAV --cc --exe --top-module gpu_test --Mdir "$O" \
    --build -j 4 -CFLAGS "$flags -I$G -O3" fpga/rtl/gpu_test.v fpga/rtl/gpu_span.v \
    "$PWD/fpga/tb/gpu_replay.cpp" "$O"/{raster,race,voxel}.o >"$O/build.log"
if [[ ${1:-} == --capture ]]; then
    guest=gpu
    if [[ -n $flags ]]; then guest=gpu-index; fi
    if [[ ${CLOCK_TEST:-0} == 1 ]]; then guest=gpu-clock-test; fi
    exec "$O/Vgpu_test" --capture "${2:-firmware/build/$guest/target.capture}"
fi
# Set GPU_JOBS to run independent serial simulations concurrently.
jobs=${GPU_JOBS:-1}
[[ "$jobs" =~ ^[1-9][0-9]*$ ]] || exit 2
failed=0
children=()
collect() {
    local pid
    for pid in "${children[@]}"; do wait "$pid" || failed=1; done
    children=()
}
for path in cube island islandfast race mesa race120 mesa120 race192 mesa192 racetrial mesatrial; do
    case "$path" in
        cube) step=42;;
        race*|mesa*) step=500;;
        *) step=100;;
    esac
    "$O/Vgpu_test" "$path" 0 "${1:-$step}" &
    children+=("$!")
    if (( ${#children[@]} >= jobs )); then collect; fi
done
collect
exit "$failed"
