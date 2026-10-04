#!/usr/bin/env bash
# ============================================================
# Galdhold для Windows (x86_64): кросс-сборка на Linux.
#
#   tools/windows/build.sh
#
# Решение автора 2 октября 2026 (ROADMAP/Полноценная нативная
# поддержка Windows…, раздел 5): сборка — на Linux, тем же clang,
# минутами Linux-раннера (Р12). Набор — tools/windows/toolchain.cmake:
# clang и lld поверх MinGW-w64 из пакетов, одинаковый в CI и в сессии.
#
# Нужны: clang, lld, llvm, g++-mingw-w64-x86-64-posix, cmake, ninja,
# python3, glslc или glslangValidator, зависимости third_party
# (tools/hostcheck/run.sh --deps). zlib
# берётся здесь — по коммиту, как GLM: на Linux она системная, а в
# Windows её нет.
#
# Итог — build/windows/Galdhold/ (программа, ассеты, уведомления
# лицензий) и архив build/windows/Galdhold-windows.zip; символы
# отладки (DWARF) — build/windows/symbols/Galdhold.debug, в архив не
# идут: по ним адреса из отчёта о падении читает llvm-symbolizer.
# ============================================================
set -e
PROJ="$(cd "$(dirname "$0")/../.." && pwd)"
TP="$PROJ/third_party"
OUT="$PROJ/build/windows"
PKG="$OUT/Galdhold"

# Зависимости — коммитами со сверкой (tools/deps.sh); zlib — только
# здесь: на Android и Linux она системная.
"$PROJ/tools/deps.sh" glm entt tomlplusplus Vulkan-Headers SDL zlib

for tool in clang++ ld.lld llvm-dlltool cmake ninja python3; do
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
"$OBJCOPY" --only-keep-debug "$OUT/cmake/galdhold.exe" "$OUT/symbols/Galdhold.debug"
"$OBJCOPY" --strip-debug --add-gnu-debuglink="$OUT/symbols/Galdhold.debug" \
           "$OUT/cmake/galdhold.exe" "$PKG/Galdhold.exe"

echo "==> Архив..."
rm -f "$OUT/Galdhold-windows.zip"
( cd "$OUT" && python3 -c "
import os, sys, zipfile
with zipfile.ZipFile('Galdhold-windows.zip', 'w', zipfile.ZIP_DEFLATED) as z:
    for root, _, files in os.walk('Galdhold'):
        for n in sorted(files):
            z.write(os.path.join(root, n))
" )
# Растровых картинок нет и в сборке Windows — как в APK.
python3 "$PROJ/tools/hostcheck/check_raster.py" --zip "$OUT/Galdhold-windows.zip"

echo "✓ собрано: $PKG/Galdhold.exe, архив $OUT/Galdhold-windows.zip"
