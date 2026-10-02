#!/usr/bin/env bash
# ============================================================
# VoxelRPG для Windows (x86_64): кросс-сборка на Linux.
#
#   tools/windows/build.sh
#
# Решение автора 2 октября 2026 (ROADMAP/Полноценная нативная
# поддержка Windows…, раздел 5): сборка — на Linux, тем же clang,
# минутами Linux-раннера (Р12). Набор — tools/windows/toolchain.cmake:
# clang и lld поверх MinGW-w64 из пакетов, одинаковый в CI и в сессии.
#
# Нужны: clang, lld, g++-mingw-w64-x86-64-posix, cmake, ninja,
# python3, glslc или glslangValidator, зависимости third_party
# (tools/hostcheck/run.sh --deps). zlib
# берётся здесь — по коммиту, как GLM: на Linux она системная, а в
# Windows её нет.
#
# Итог — build/windows/VoxelRPG/ (программа, ассеты, уведомления
# лицензий) и архив build/windows/VoxelRPG-windows.zip; символы
# отладки (DWARF) — build/windows/symbols/VoxelRPG.debug, в архив не
# идут: по ним адреса из отчёта о падении читает llvm-symbolizer.
# ============================================================
set -e
PROJ="$(cd "$(dirname "$0")/../.." && pwd)"
TP="$PROJ/third_party"
OUT="$PROJ/build/windows"
PKG="$OUT/VoxelRPG"

# zlib 1.3.1 — коммит тега v1.3.1. Тег можно переписать, коммит — нет.
ZLIB_COMMIT=51b7f2abdade71cd9bb0e7a373ef2610ec6f9daf

for dep in glm entt Vulkan-Headers tomlplusplus SDL; do
    [ -d "$TP/$dep" ] || { echo "windows: нет $TP/$dep — запустите tools/hostcheck/run.sh --deps"; exit 1; }
done
if [ "$(git -C "$TP/zlib" rev-parse HEAD 2>/dev/null)" != "$ZLIB_COMMIT" ]; then
    echo "==> Получаю zlib $ZLIB_COMMIT..."
    rm -rf "$TP/zlib" && mkdir -p "$TP/zlib"
    { git -C "$TP/zlib" init -q &&
      git -C "$TP/zlib" fetch -q --depth=1 https://github.com/madler/zlib.git "$ZLIB_COMMIT" &&
      git -C "$TP/zlib" -c advice.detachedHead=false checkout -q FETCH_HEAD; } || {
        echo "windows: не удалось получить zlib"; exit 1; }
fi

for tool in clang++ ld.lld x86_64-w64-mingw32-dlltool cmake ninja python3; do
    command -v "$tool" >/dev/null || { echo "windows: нет $tool (пакеты — в начале файла)"; exit 1; }
done
[ -d /usr/lib/gcc/x86_64-w64-mingw32 ] || {
    echo "windows: нет MinGW-w64 — поставьте g++-mingw-w64-x86-64-posix"; exit 1; }

echo "==> Ассеты..."
rm -rf "$PKG" && mkdir -p "$PKG/assets/shaders"
. "$PROJ/tools/glsl-cc.sh"
glsl_find || { echo "windows: $(glsl_hint)"; exit 1; }
for f in "$PROJ"/app/src/main/cpp/shaders/*.vert "$PROJ"/app/src/main/cpp/shaders/*.frag; do
    glsl_compile "$f" "$PKG/assets/shaders/$(basename "$f").spv"
done
# Файлы контента и уведомления лицензий — как в APK и в сборке для
# Linux (tools/desktop/run.sh): игра читает их из каталога ассетов.
cp -r "$PROJ/app/src/main/data/." "$PKG/assets/"
cp "$PROJ/app/src/main/legal/THIRD_PARTY_NOTICES.txt" "$PKG/assets/"
cp "$PROJ/app/src/main/legal/THIRD_PARTY_NOTICES.txt" "$PKG/"

echo "==> Сборка..."
cmake -S "$PROJ/tools/desktop" -B "$OUT/cmake" -G Ninja \
      -DCMAKE_TOOLCHAIN_FILE="$PROJ/tools/windows/toolchain.cmake" \
      -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$OUT/cmake" --parallel
mkdir -p "$OUT/symbols"
OBJCOPY="$(command -v llvm-objcopy || command -v x86_64-w64-mingw32-objcopy)"
"$OBJCOPY" --only-keep-debug "$OUT/cmake/voxelrpg.exe" "$OUT/symbols/VoxelRPG.debug"
"$OBJCOPY" --strip-debug --add-gnu-debuglink="$OUT/symbols/VoxelRPG.debug" \
           "$OUT/cmake/voxelrpg.exe" "$PKG/VoxelRPG.exe"

echo "==> Архив..."
rm -f "$OUT/VoxelRPG-windows.zip"
( cd "$OUT" && python3 -c "
import os, sys, zipfile
with zipfile.ZipFile('VoxelRPG-windows.zip', 'w', zipfile.ZIP_DEFLATED) as z:
    for root, _, files in os.walk('VoxelRPG'):
        for n in sorted(files):
            z.write(os.path.join(root, n))
" )
# Растровых картинок нет и в сборке Windows — как в APK.
python3 "$PROJ/tools/hostcheck/check_raster.py" --zip "$OUT/VoxelRPG-windows.zip"

echo "✓ собрано: $PKG/VoxelRPG.exe, архив $OUT/VoxelRPG-windows.zip"
