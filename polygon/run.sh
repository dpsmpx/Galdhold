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
#   polygon/run.sh --gpubench [ключи] — цена полноэкранного прохода
#                               шейдерами движка (polygon/src/gpubench.cpp)
#   polygon/run.sh --bench [подстрока] — замеры горячих участков кадра
#                               движка (polygon/src/bench.cpp)
#   polygon/run.sh --soak [ключи] — длинная сессия движка с двумя
#                               участниками (polygon/src/soak.cpp)
#   polygon/run.sh --measure  — замер кадра движка: развёртка проходов,
#                               цена настроек, динамическое разрешение и
#                               частота кадров (polygon/src/measure.h) на
#                               поверхности без экрана; тот же, что кнопка
#                               MEASURE на телефоне
#   polygon/run.sh --touch    — окно с управлением касаниями, как на
#                               телефоне (мышью)
#
# APK полигона для телефона — gradle: ./build_gradle.sh polygon
# (или ./gradlew :polygon:assembleDebug); готовые сборки — в ветке apk-build
# (CLAUDE.md, docs/PROCESS.md «Сборки для скачивания»).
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
[ "${1:-}" = "--gpubench" ] && { MODE=gpubench; shift; }
[ "${1:-}" = "--bench" ] && { MODE=bench; shift; }
[ "${1:-}" = "--soak" ] && { MODE=soak; shift; }
[ "${1:-}" = "--measure" ] && { MODE=measure; shift; }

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
OPT=""; [ "$GLSL_CC_KIND" = glslc ] && OPT="-O"
for f in "$PROJ"/app/src/main/cpp/shaders/*.vert "$PROJ"/app/src/main/cpp/shaders/*.frag; do
    glsl_compile "$f" "$OUT/assets/shaders/$(basename "$f").spv" $OPT
done
# Опорные шейдеры замера — свои у полигона, рядом с ассетами.
glsl_compile "$PROJ/polygon/shaders/gpubench_flat.frag" "$OUT/assets/gpubench_flat.frag.spv" $OPT
glsl_compile "$PROJ/polygon/shaders/gpubench_voxel_probe.vert" "$OUT/assets/gpubench_voxel_probe.vert.spv" $OPT
glsl_compile "$PROJ/polygon/shaders/gpubench_voxel_probe.vert" "$OUT/assets/gpubench_water_probe.vert.spv" $OPT -DWATER

if [ -z "${CXX:-}" ] && command -v clang++ >/dev/null 2>&1; then
    export CC=clang CXX=clang++
fi
GEN=""
command -v ninja >/dev/null 2>&1 && GEN="-G Ninja"

if [ "$MODE" = bench ] || [ "$MODE" = soak ]; then
    # Замеры — с полной оптимизацией: без неё меряется компилятор.
    echo "==> Сборка для замеров..."
    cmake -S "$PROJ/polygon" -B "$OUT/release" $GEN -DPOLYGON_SDL=OFF \
          -DCMAKE_BUILD_TYPE=Release >/dev/null
    cmake --build "$OUT/release" --parallel
    cd "$PROJ"
    exec "$OUT/release/polygon" "--$MODE" --assets "$OUT/assets" "$@"
fi

if [ "$MODE" = auto ] || [ "$MODE" = gpubench ] || [ "$MODE" = measure ]; then
    echo "==> Сборка без окна..."
    cmake -S "$PROJ/polygon" -B "$OUT/headless" $GEN -DPOLYGON_SDL=OFF \
          -DCMAKE_BUILD_TYPE= -DCMAKE_CXX_FLAGS="-O1 -g0" >/dev/null
    cmake --build "$OUT/headless" --parallel
    cd "$PROJ"
    export VK_ICD_FILENAMES="${VK_ICD_FILENAMES:-/usr/share/vulkan/icd.d/lvp_icd.json}"
    if [ "$MODE" = measure ]; then
        echo "==> Замер кадра движка (около восьми минут)..."
        exec "$OUT/headless/polygon" --measure --assets "$OUT/assets" --data "$OUT/data" "$@"
    fi
    if [ "$MODE" = gpubench ]; then
        echo "==> Замер полноэкранного прохода..."
        exec "$OUT/headless/polygon" --gpubench --assets "$OUT/assets" \
             --bench-assets "$OUT/assets" "$@"
    fi
    echo "==> Автоматический режим..."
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
