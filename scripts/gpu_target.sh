#!/usr/bin/env bash
# Standalone host reference and a separate ARM call harness.
# Neither artifact is an installable image. Run AFTER building gpu-image.
set -euo pipefail
cd "$(dirname "$0")/.."
G=firmware/src/gpu
O=firmware/build/gpu
if [[ ${CLOCK_TEST:-0} == 1 ]]; then O=firmware/build/gpu-clock-test; fi
if [[ ${INDEX_TEST:-1} == 1 && ${CLOCK_TEST:-0} != 1 ]]; then O=firmware/build/gpu-index; fi
BIN=guest-gpu.bin
ELF=guest-gpu.elf
if [[ ${MANAGED:-0} == 1 ]]; then
    O=firmware/build/arcade
    BIN=arcade.arc3
    ELF=arcade.elf
fi
T=firmware/tests/gpu_target.c
P=${CROSS_COMPILE:-arm-none-eabi-}
python3 scripts/gpu_art.py --out "$O/gpu_road_art.inc" --check
C=(-std=c11 -O2 -Wall -Wextra -Werror -I"$G" -I"$O")
if [[ ${MANAGED:-0} == 1 ]]; then C+=(-DGPU_RALLY); fi
# Match the guest compiler's fused multiply-add rounding. Without FMA,
# a texture coordinate can differ by one fixed-point unit on the cube.
if ! gcc -march=native -dM -E - </dev/null | grep -E '^#define (__FMA__|__ARM_FEATURE_FMA) ' >/dev/null; then
    echo "An FMA-capable native compiler target is required for packet parity." >&2
    exit 1
fi
gcc "${C[@]}" -march=native -ffp-contract=fast "$T" "$G"/{raster,race,voxel,city}.c -lm -o "$O/target-ref"
"$O/target-ref" > "$O/target.frames"
"${P}gcc" "${C[@]}" -mcpu=cortex-m4 -mthumb -mfloat-abi=hard -mfpu=fpv4-sp-d16 \
    -DTARGET_FIXTURE -nostdlib -Wl,--just-symbols="$O/$ELF",-Ttext=0x08100000,-e,fixture \
    "$T" -o "$O/target.elf"
"${P}objcopy" -O binary -j .text -j .rodata "$O/target.elf" "$O/target.shim"
"${P}nm" --defined-only "$O/target.elf" | grep ' T fixture$' > "$O/target.entry"
"${P}objdump" -d "$O/target.elf" > "$O/target.asm"
grep -E 'bl.*<(race_tick|encode_line|voxel_tick|reference|demo)>' "$O/target.asm"
wc -c "$O"/target.{shim,frames}
(cd "$O" && sha256sum $BIN $ELF.symbols target.{frames,entry,shim} > target.sha256)
