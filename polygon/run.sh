#!/usr/bin/env bash
# ============================================================
# Полигон движка: сборка и запуск (docs/ARCHITECTURE.md §1.7).
#
#   polygon/run.sh            — собрать с окном SDL3 и запустить
#   polygon/run.sh --build    — только собрать
#   polygon/run.sh --auto     — автоматический режим: сборка без SDL,
#                               кадры на поверхности без экрана
#                               (lavapipe) со слоем проверки Vulkan
#   polygon/run.sh --auto --no-gpu — то же без кадров, только логика
#
# Нужны: clang или gcc, cmake, ninja (или make), загрузчик Vulkan и
# драйвер (для --auto — lavapipe: mesa-vulkan-drivers), glslc или
# glslangValidator. Для окна — SDL3 в third_party/SDL (его берёт
# tools/desktop/run.sh) и заголовки X11 или Wayland.
# ============================================================
set -e
PROJ="$(cd "$(dirname "$0")/.." && pwd)"
TP="$PROJ/third_party"
OUT="$PROJ/build/polygon"

MODE=window
[ "${1:-}" = "--build" ] && MODE=build
[ "${1:-}" = "--auto" ] && { MODE=auto; shift; }

for dep in glm entt Vulkan-Headers tomlplusplus; do
    [ -d "$TP/$dep" ] || { echo "polygon: нет $TP/$dep — запустите tools/hostcheck/run.sh, он их скачает"; exit 1; }
done

# Ассеты: шейдеры движка и данные полигона — в одном каталоге.
echo "==> Шейдеры и данные..."
. "$PROJ/tools/glsl-cc.sh"
glsl_find || { echo "polygon: $(glsl_hint)"; exit 1; }
mkdir -p "$OUT/assets/shaders"
rm -rf "$OUT/assets/content"
cp -r "$PROJ/polygon/data/." "$OUT/assets/"
for f in "$PROJ"/app/src/main/cpp/shaders/*.vert "$PROJ"/app/src/main/cpp/shaders/*.frag; do
    glsl_compile "$f" "$OUT/assets/shaders/$(basename "$f").spv"
done

if [ -z "${CXX:-}" ] && command -v clang++ >/dev/null 2>&1; then
    export CC=clang CXX=clang++
fi
GEN=""
command -v ninja >/dev/null 2>&1 && GEN="-G Ninja"

if [ "$MODE" = auto ]; then
    echo "==> Сборка без окна..."
    cmake -S "$PROJ/polygon" -B "$OUT/headless" $GEN -DPOLYGON_SDL=OFF \
          -DCMAKE_BUILD_TYPE= -DCMAKE_CXX_FLAGS="-O1 -g0" >/dev/null
    cmake --build "$OUT/headless" --parallel
    echo "==> Автоматический режим..."
    cd "$PROJ"
    VK_ICD_FILENAMES="${VK_ICD_FILENAMES:-/usr/share/vulkan/icd.d/lvp_icd.json}" \
        exec "$OUT/headless/polygon" --auto --assets "$OUT/assets" --data "$OUT/data" "$@"
fi

[ -d "$TP/SDL" ] || { echo "polygon: нет third_party/SDL — его берёт tools/desktop/run.sh"; exit 1; }
echo "==> Сборка..."
cmake -S "$PROJ/polygon" -B "$OUT/cmake" $GEN -DCMAKE_BUILD_TYPE=RelWithDebInfo \
      ${DESKTOP_CMAKE_ARGS:-} >/dev/null
cmake --build "$OUT/cmake" --parallel
[ "$MODE" = build ] && { echo "✓ собрано: $OUT/cmake/polygon"; exit 0; }

echo "==> Запуск..."
cd "$PROJ"
exec "$OUT/cmake/polygon" --assets "$OUT/assets" "$@"
