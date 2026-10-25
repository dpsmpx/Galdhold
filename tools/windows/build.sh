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
# отладки (DWARF) — build/windows/symbols/Galdhold.debug и копией по
# коммиту сборки, symbols/<коммит>/Galdhold.debug, в архив не идут: по
# ним адреса из отчёта о падении читает tools/symbolize.sh — сам
# находит символы сборки, названной в отчёте.
#
# Сборка воспроизводимая: один коммит — одни байты программы и архива
# (без метки времени PE, пути от корня репозитория, записи архива
# по порядку и со временем коммита).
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

# Значок файла программы (решение автора 25 октября 2026): тот же
# вектор монограммы, что у значка Android и окна (ui::drawLogoIcon).
# .ico рисует программа машины сборки — в build/, не в репозиторий и
# не отдельным файлом в архив: только в ресурсы Galdhold.exe.
echo "==> Значок программы..."
mkdir -p "$OUT/icon"
clang++ -std=c++20 -O2 -I"$PROJ/app/src/main/cpp/src" \
        "$PROJ/tools/windows/make_icon.cpp" "$PROJ/app/src/main/cpp/src/ui/logo_icon.cpp" \
        -o "$OUT/icon/make_icon"
"$OUT/icon/make_icon" "$OUT/icon/galdhold.ico"
printf '1 ICON "%s"\n' "$OUT/icon/galdhold.ico" > "$OUT/icon/icon.rc"

echo "==> Сборка..."
cmake -S "$PROJ/tools/desktop" -B "$OUT/cmake" -G Ninja \
      -DCMAKE_TOOLCHAIN_FILE="$PROJ/tools/windows/toolchain.cmake" \
      -DVOXEL_WINDOWS_ICON_RC="$OUT/icon/icon.rc" \
      -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$OUT/cmake" --parallel
mkdir -p "$OUT/symbols"
OBJCOPY="$(command -v llvm-objcopy || command -v x86_64-w64-mingw32-objcopy)"
"$OBJCOPY" --only-keep-debug "$OUT/cmake/galdhold.exe" "$OUT/symbols/Galdhold.debug"
"$OBJCOPY" --strip-debug --add-gnu-debuglink="$OUT/symbols/Galdhold.debug" \
           "$OUT/cmake/galdhold.exe" "$PKG/Galdhold.exe"
# Символы — и под коммитом сборки: отчёт о падении называет сборку
# («сборка: …»), и tools/symbolize.sh берёт символы ровно её. Где
# хранить их для сборок игрокам — решение автора (аудит Windows, S3):
# каталог по коммиту годится для любого места.
BUILD="$(sed -n 's/.*VOXEL_BUILD_SHA "\(.*\)".*/\1/p' "$OUT/cmake/generated/build_sha.h")"
if [ -n "$BUILD" ]; then
    mkdir -p "$OUT/symbols/$BUILD"
    ln -f "$OUT/symbols/Galdhold.debug" "$OUT/symbols/$BUILD/Galdhold.debug"
    printf '%s\n' "$BUILD" > "$OUT/symbols/Galdhold.debug.build"
    # Локально — символы пяти последних сборок (около 90 МБ каждая):
    # хранить их для сборок игрокам — не здесь (S3).
    ls -1dt "$OUT"/symbols/*/ 2>/dev/null | tail -n +6 | xargs -r rm -rf
fi

echo "==> Архив..."
rm -f "$OUT/Galdhold-windows.zip"
# Записи — по порядку имён, время — коммита, права — одни: архив того
# же коммита байт в байт тот же.
STAMP="$(git -C "$PROJ" log -1 --format=%ct 2>/dev/null || echo 315532800)"
( cd "$OUT" && python3 -c "
import os, sys, time, zipfile
stamp = time.gmtime(max(int(sys.argv[1]), 315532800))[:6]
with zipfile.ZipFile('Galdhold-windows.zip', 'w', zipfile.ZIP_DEFLATED) as z:
    for root, dirs, files in os.walk('Galdhold'):
        dirs.sort()
        for n in sorted(files):
            path = os.path.join(root, n)
            info = zipfile.ZipInfo(path, stamp)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = (0o755 if n.endswith('.exe') else 0o644) << 16
            with open(path, 'rb') as f:
                z.writestr(info, f.read())
" "$STAMP" )
# Растровых картинок нет и в сборке Windows — как в APK.
python3 "$PROJ/tools/hostcheck/check_raster.py" --zip "$OUT/Galdhold-windows.zip"

echo "✓ собрано: $PKG/Galdhold.exe, архив $OUT/Galdhold-windows.zip"
