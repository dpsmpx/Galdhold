#!/usr/bin/env bash
# ============================================================
# Замеры горячих участков Galdhold на хосте, без устройства: рельеф и
# музыка игры. Замеры движка — polygon/run.sh --bench.
# Смотри tools/bench/bench.cpp — там же описано, как читать числа.
#
#   ./tools/bench/run.sh
#   ./tools/bench/run.sh генерация  — только замеры с этой подстрокой
# ============================================================
set -eu

PROJ="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="$PROJ/build/bench"
TP="$PROJ/third_party"
SRC="$PROJ/app/src/main/cpp/src"
CXX="${CXX:-clang++}"

command -v "$CXX" >/dev/null 2>&1 || { echo "bench: не найден $CXX"; exit 1; }
[ -d "$TP/glm/glm" ] || {
    echo "bench: нет third_party/glm — запустите сначала ./tools/hostcheck/run.sh"
    exit 1; }

mkdir -p "$OUT"

# Заглушки Android/Vulkan: тот же файл, что у hostcheck.
"${CC:-clang}" -c -O2 -o "$OUT/stubs.o" "$PROJ/tools/hostcheck/stubs.c" \
    -I "$PROJ/tools/hostcheck/include" -isystem "$TP/Vulkan-Headers/include" \
    -DVK_USE_PLATFORM_ANDROID_KHR

# -O2: без оптимизации замеры меряют не код, а компилятор.
"$CXX" -std=c++20 -O2 -g0 \
    -D__ANDROID__ -DVK_USE_PLATFORM_ANDROID_KHR \
    -DGLM_FORCE_DEPTH_ZERO_TO_ONE -DGLM_ENABLE_EXPERIMENTAL -DHOSTCHECK=1 \
    -I "$SRC" -I "$PROJ/tools/hostcheck/include" \
    -isystem "$TP/glm" -isystem "$TP/Vulkan-Headers/include" \
    -o "$OUT/bench" \
    "$PROJ/tools/bench/bench.cpp" \
    "$SRC"/world/{chunk,block_light,voxel_layers,block,block_types,terrain,biome,noise,features,earthworks,building_plan,dungeon,interiors,slice,story_sites,hydrology,landform,flora,chunk_manager,voxel_world}.cpp \
    "$SRC"/audio/{audio_engine,sound,sound_registry}.cpp \
    "$SRC"/physics/raycast.cpp \
    "$SRC"/config/settings.cpp "$SRC"/config/graphics.cpp \
    "$SRC"/core/{crashlog,debug_metrics,det_math,log_ring,file_io,job_system,shared_dir}.cpp \
    "$OUT/stubs.o" \
    -lpthread -ldl

"$OUT/bench" "$@"
