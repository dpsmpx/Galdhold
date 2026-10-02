#!/usr/bin/env bash
# ============================================================
# Системный слой Windows под Wine: tools/windows/wincheck.cpp.
#
#   tools/windows/check.sh
#
# Тем же набором, что tools/windows/build.sh (toolchain.cmake), собирает
# проверку из настоящего кода игры — core/file_io, журнал, настройки,
# файл сохранения с zlib — и запускает её под Wine. Нужны те же
# пакеты, что для сборки, и wine64; zlib — third_party/zlib (её
# получает tools/windows/build.sh).
#
# Wine переводит имена файлов Windows в имена Linux по локали: в
# локали C кириллицу в пути ему не записать, поэтому — C.UTF-8. На
# настоящей Windows имена и так в UTF-16.
# ============================================================
set -eo pipefail
PROJ="$(cd "$(dirname "$0")/../.." && pwd)"
TP="$PROJ/third_party"
SRC="$PROJ/app/src/main/cpp/src"
OUT="$PROJ/build/windows/check"

WINE="$(command -v wine64 || true)"
[ -z "$WINE" ] && [ -x /usr/lib/wine/wine64 ] && WINE=/usr/lib/wine/wine64
[ -n "$WINE" ] || { echo "windows/check: нет wine64"; exit 1; }
[ -f "$TP/zlib/zlib.h" ] || { echo "windows/check: нет third_party/zlib — сначала tools/windows/build.sh"; exit 1; }

echo "==> Сборка проверки..."
rm -rf "$OUT" && mkdir -p "$OUT/obj"
CC="clang --target=x86_64-w64-mingw32"
CXX="clang++ --target=x86_64-w64-mingw32"
for f in adler32 compress crc32 deflate inffast inflate inftrees trees uncompr zutil; do
    $CC -O2 -w -c "$TP/zlib/$f.c" -o "$OUT/obj/z_$f.o"
done
# Флаги — как у игры под Windows (tools/desktop/CMakeLists.txt).
$CXX -fuse-ld=lld -static -std=c++20 -O1 -femulated-tls -fno-exceptions -fno-rtti \
     -I"$SRC" -isystem "$TP/zlib" -isystem "$TP/glm" \
     "$PROJ/tools/windows/wincheck.cpp" \
     "$SRC"/core/{file_io,crashlog,shared_dir,frame_pacer,job_system}.cpp \
     "$SRC"/config/{settings,graphics}.cpp \
     "$SRC"/save/{save_file,zlib_util}.cpp \
     "$OUT"/obj/z_*.o -lpthread -lwinmm -o "$OUT/wincheck.exe"

echo "==> Под Wine..."
cd "$OUT"
export WINEPREFIX="$OUT/wineprefix" WINEDEBUG=-all LANG=C.UTF-8 LC_ALL=C.UTF-8
"$WINE" ./wincheck.exe 2>/dev/null | grep -v '^\['
