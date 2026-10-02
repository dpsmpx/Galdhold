#!/usr/bin/env bash
# ============================================================
# VoxelRPG на компьютере (SDL3, Linux): сборка и запуск.
#
#   tools/desktop/run.sh            — собрать и запустить
#   tools/desktop/run.sh --build    — только собрать
#
# Нужны: clang или gcc, cmake, ninja (или make), загрузчик Vulkan
# (libvulkan1) и драйвер, заголовки X11 или Wayland для окна SDL,
# glslc или glslangValidator для шейдеров. SDL3 берётся исходниками
# в third_party/SDL (закреплённая версия) и собирается статически.
#
# Управление: мышь — палец (касание, свайп, кнопки интерфейса);
# WASD — движение, стрелки — взгляд; пробел — прыжок, F — атака,
# E — взаимодействие, Q — предмет, Z — ломать, C — ставить,
# Shift — бег, Ctrl — рывок, R — защита, P — пауза, Esc — назад.
# Геймпад — как на телефоне.
# ============================================================
set -e
PROJ="$(cd "$(dirname "$0")/../.." && pwd)"
TP="$PROJ/third_party"
OUT="$PROJ/build/desktop"
SDL_TAG="release-3.4.16"

ONLY_BUILD=0
[ "${1:-}" = "--build" ] && ONLY_BUILD=1

if [ ! -d "$TP/SDL" ]; then
    echo "==> SDL3 ($SDL_TAG)..."
    git clone -q --depth 1 --branch "$SDL_TAG" \
        https://github.com/libsdl-org/SDL.git "$TP/SDL"
fi
for dep in glm entt Vulkan-Headers tomlplusplus; do
    [ -d "$TP/$dep" ] || { echo "desktop: нет $TP/$dep — запустите tools/hostcheck/run.sh, он их скачает"; exit 1; }
done

echo "==> Шейдеры..."
. "$PROJ/tools/glsl-cc.sh"
glsl_find || { echo "desktop: $(glsl_hint)"; exit 1; }
mkdir -p "$OUT/assets/shaders"
# Файлы контента — рядом с шейдерами, как в APK: игра читает их из
# того же каталога ассетов.
rm -rf "$OUT/assets/content"
cp -r "$PROJ/app/src/main/data/." "$OUT/assets/"
# Уведомления сторонних лицензий — в корень ассетов, как в APK
# (app/build.gradle): их показывает экран «Правовая информация».
cp "$PROJ/app/src/main/legal/THIRD_PARTY_NOTICES.txt" "$OUT/assets/"
for f in "$PROJ"/app/src/main/cpp/shaders/*.vert "$PROJ"/app/src/main/cpp/shaders/*.frag; do
    glsl_compile "$f" "$OUT/assets/shaders/$(basename "$f").spv"
done

echo "==> Сборка..."
# Компилятор — clang, как у hostcheck и NDK: предупреждения и
# поведение те же, что проверяются. Нет clang — тот, что есть.
if [ -z "${CXX:-}" ] && command -v clang++ >/dev/null 2>&1; then
    export CC=clang CXX=clang++
fi
GEN=""
command -v ninja >/dev/null 2>&1 && GEN="-G Ninja"
# DESKTOP_CMAKE_ARGS — лишние параметры сборки, например выключить
# расширения X11, для которых на машине нет заголовков:
#   DESKTOP_CMAKE_ARGS="-DSDL_X11_XCURSOR=OFF -DSDL_X11_XINPUT=OFF"
cmake -S "$PROJ/tools/desktop" -B "$OUT/cmake" $GEN -DCMAKE_BUILD_TYPE=RelWithDebInfo \
      ${DESKTOP_CMAKE_ARGS:-} >/dev/null
cmake --build "$OUT/cmake" --parallel

[ "$ONLY_BUILD" -eq 1 ] && { echo "✓ собрано: $OUT/cmake/voxelrpg"; exit 0; }

echo "==> Запуск..."
cd "$PROJ"
exec "$OUT/cmake/voxelrpg" "$OUT/assets"
