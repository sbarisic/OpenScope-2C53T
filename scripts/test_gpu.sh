#!/usr/bin/env bash
# Host raster, simulation and replay checks. No serial access.
set -euo pipefail
cd "$(dirname "$0")/.."
G=firmware/src/gpu
O=fpga/out/gpu
mkdir -p "$O"
python3 scripts/gpu_art.py --mips --out "$O/gpu_road_art.inc"
python3 scripts/gpu_art.py --mips --out "$O/gpu_road_art.inc" --check
bash scripts/test_gpu_config.sh
C=(-std=c11 -O2 -Wall -Wextra -Werror -I"$G" -I"$O")
python3 scripts/gpu_font.py firmware/src/fonts/can_font.h "$O/gpu_font_data.h"
gcc "${C[@]}" -DGPU_RALLY firmware/tests/gpu_rally.c "$G"/raster.c -lm -o "$O/rally"
"$O/rally" "$O/handling.csv"
gcc "${C[@]}" -DGPU_RALLY firmware/tests/gpu_city.c "$G"/{raster,race,city}.c -lm -o "$O/city"
"$O/city"
gcc "${C[@]}" firmware/tests/gpu_phase.c -lm -o "$O/phase"
"$O/phase"
gcc "${C[@]}" -I"$O" firmware/tests/gpu_font.c -o "$O/font"
"$O/font"
gcc "${C[@]}" -I"$O" -Ifirmware/src/drivers firmware/tests/gpu_launcher.c "$G"/raster.c -lm -o "$O/launcher"
"$O/launcher"
gcc "${C[@]}" -DGPU_RALLY -Ifirmware/src/drivers firmware/tests/gpu_launcher.c "$G"/raster.c -lm -o "$O/city-launcher"
"$O/city-launcher"
gcc "${C[@]}" firmware/tests/gpu_console.c -o "$O/console"
"$O/console"
gcc "${C[@]}" firmware/tests/gpu_upload.c -o "$O/upload"
"$O/upload"
gcc "${C[@]}" firmware/tests/gpu_audio.c "$G"/engine.c -o "$O/audio"
"$O/audio"
gcc "${C[@]}" -DGPU_INDEX_TEST -Ifirmware/src/ui -Ifirmware/src/tasks firmware/tests/gpu_session.c firmware/src/tasks/keys.c \
    "$G"/{raster,race,voxel,engine}.c -lm -o "$O/session"
"$O/session"
gcc "${C[@]}" -DGPU_CLOCK_PROBE -Ifirmware/src/ui -Ifirmware/src/tasks firmware/tests/gpu_session.c firmware/src/tasks/keys.c \
    "$G"/{raster,race,voxel,engine}.c -lm -o "$O/clock-session"
"$O/clock-session"
gcc "${C[@]}" firmware/tests/gpu_material.c -lm -o "$O/material"
"$O/material"
python3 scripts/test_gpu_host.py
python3 scripts/test_gpu_controls.py "$O/session"
gcc "${C[@]}" -DGPU_INDEX_TEST -DGPU_RALLY -Ifirmware/src/ui -Ifirmware/src/tasks firmware/tests/gpu_session.c firmware/src/tasks/keys.c \
    "$G"/{raster,race,city,engine}.c -lm -o "$O/city-session"
"$O/city-session"
python3 scripts/test_gpu_controls.py "$O/city-session" --city
gcc "${C[@]}" firmware/tests/gpu_padding.c -lm -o "$O/padding"
"$O/padding"
for test in properties mapping race trial voxel explore trace load islands present grid cost; do
    gcc "${C[@]}" "firmware/tests/gpu_$test.c" "$G"/{raster,race,voxel}.c -lm -o "$O/$test"
done
"$O/properties"
gcc "${C[@]}" firmware/tests/gpu_preview.c "$G"/{raster,race,voxel,engine}.c -lm -o "$O/preview"
"$O/mapping"
"$O/race"
"$O/trial"
gcc "${C[@]}" firmware/tests/gpu_guide.c "$G"/raster.c -lm -o "$O/guide"
"$O/guide"
"$O/voxel"
"$O/explore"
"$O/load"
"$O/grid"
"$O/cost" > "$O/scene-cost.csv"
"$O/islands"
"$O/present"
gcc "${C[@]}" -DGPU_INDEX_TEST firmware/tests/gpu_present.c "$G"/{raster,race,voxel}.c -lm -o "$O/index-present"
"$O/index-present"
if [ "${REPLAY:-0}" = 1 ]; then "$O/preview" --verify; fi
if [ "${SANITIZE:-0}" = 1 ]; then
    for test in properties present grid explore trial; do
        gcc "${C[@]}" -g -O1 -fsanitize=address,undefined,float-cast-overflow -fno-sanitize-recover=all \
            -fsanitize-address-use-after-scope -fno-omit-frame-pointer \
            "firmware/tests/gpu_$test.c" "$G"/{raster,race,voxel}.c -lm -o "$O/asan-$test"
        case "$test" in
            grid|explore) "$O/asan-$test" "${STRESS_POSES:-3000}" ;;
            *) "$O/asan-$test" ;;
        esac
    done
fi
cd fpga
B=${FPGA_TOOLCHAIN:-$PWD/.toolchain}/oss-cad-suite/bin
for test in test span trace; do
    "$B/iverilog" -g2012 -DSIM_BEHAV -s tb -o out/gpu/sim-"$test" rtl/gpu*.v tb/tb_gpu_"$test".v
    if [ "$test" = trace ]; then
        for n in "0 cube" "42 cube" "605 race" "605 mesa" "1300 park" "550 voxel"; do
            read -r tick scene <<< "$n"
            out/gpu/trace "$tick" "$scene" >out/gpu/trace.hex
            "$B/vvp" -n out/gpu/sim-trace
        done
    else
        "$B/vvp" -n out/gpu/sim-"$test"
    fi
done
