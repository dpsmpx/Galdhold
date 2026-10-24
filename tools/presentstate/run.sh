#!/usr/bin/env bash
# ============================================================
# Кадр живого мира ролика для vkcheck: см. tools/presentstate/presentstate.cpp.
#
#   ./tools/presentstate/run.sh --shot 2 --at 0.5 --out build/present/village.bin
#   ./tools/vkcheck/run.sh --present-state build/present/village.bin
# ============================================================
set -eu

PROJ="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="$PROJ/build/presentstate"
TP="$PROJ/third_party"
SRC="$PROJ/app/src/main/cpp/src"
CXX="${CXX:-clang++}"

command -v "$CXX" >/dev/null 2>&1 || { echo "presentstate: не найден $CXX"; exit 1; }
[ -d "$TP/glm/glm" ] || {
    echo "presentstate: нет third_party/glm — запустите сначала ./tools/hostcheck/run.sh"
    exit 1; }

# Как soak: линкуемся с объектами игры, уже собранными проверками, —
# мир ролика тянет почти всю игру. hostcheck кладёт их в
# build/hostcheck/obj, quick.sh — в build/quick/obj.
# Объекты — из того каталога, где они свежее: полный прогон и быстрая
# сборка кладут их каждый в свой, и устаревший каталог полного прогона
# не собирался с новыми заголовками.
OBJ=""
NEWEST=0
for D in "$PROJ/build/hostcheck/obj" "$PROJ/build/quick/obj"; do
    [ -d "$D" ] && [ -n "$(ls -A "$D"/*.o 2>/dev/null)" ] || continue
    T="$(stat -c %Y "$(ls -t "$D"/*.o | head -1)")"
    if [ "$T" -gt "$NEWEST" ]; then OBJ="$D"; NEWEST="$T"; fi
done
[ -n "$OBJ" ] || {
    echo "presentstate: нет объектов игры — сначала ./tools/hostcheck/quick.sh --build"
    exit 1; }

mkdir -p "$OUT"
"$CXX" -std=c++20 -O2 -g0 \
    -D__ANDROID__ -DVK_USE_PLATFORM_ANDROID_KHR \
    -DGLM_FORCE_DEPTH_ZERO_TO_ONE -DGLM_ENABLE_EXPERIMENTAL -DENTT_NO_ETO -DHOSTCHECK=1 \
    -I "$SRC" -I "$PROJ/tools/hostcheck/include" \
    -isystem "$TP/glm" -isystem "$TP/entt/include" -isystem "$TP/tomlplusplus/include" -isystem "$TP/Vulkan-Headers/include" \
    -o "$OUT/presentstate" \
    "$PROJ/tools/presentstate/presentstate.cpp" "$OBJ"/*.o \
    -lz -lpthread -ldl

cd "$PROJ"
mkdir -p build/present
"$OUT/presentstate" "$@"
