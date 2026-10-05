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
     "$SRC"/core/{file_io,crashlog,debug_metrics,log_ring,shared_dir,frame_pacer,job_system}.cpp \
     "$SRC"/config/{settings,graphics}.cpp \
     "$SRC"/save/{save_file,zlib_util}.cpp \
     "$OUT"/obj/z_*.o -lpthread -lwinmm -o "$OUT/wincheck.exe"

echo "==> Под Wine..."
cd "$OUT"
export WINEPREFIX="$OUT/wineprefix" WINEDEBUG=-all LANG=C.UTF-8 LC_ALL=C.UTF-8
"$WINE" ./wincheck.exe 2>/dev/null | grep -v '^\['

# Без драйвера видеокарты нет и vulkan-1.dll. Импорт её отложенный
# (tools/desktop/CMakeLists.txt): программа обязана запуститься,
# сказать игроку, что нужна видеокарта с Vulkan, и выйти, — а не упасть
# до main с системным окном «не найден vulkan-1.dll». Окно ошибки Wine
# без экрана закрывает сам. Язык и журнал — из настроек игрока.
echo
echo "  программа без vulkan-1.dll"
EXE="$PROJ/build/windows/Galdhold/Galdhold.exe"
[ -f "$EXE" ] || { echo "windows/check: нет $EXE — сначала tools/windows/build.sh"; exit 1; }
DATA="$WINEPREFIX/drive_c/users/$(id -un)/AppData/Roaming/Galdhold"
rm -rf "$DATA" && mkdir -p "$DATA"
printf '[Game]\nlanguage=ru\nlog_to_file=1\n' > "$DATA/settings.cfg"
set +e
WINEDLLOVERRIDES="vulkan-1=" timeout 120 "$WINE" "$EXE" > "$OUT/novulkan.txt" 2>&1
code=$?
set -e
LOG="$DATA/galdhold.log"
fail=0
say() { if [ "$1" = ok ]; then echo "    ok   $2"; else echo "    FAIL $2"; fail=1; fi; }
[ "$code" -eq 1 ] && say ok "запустилась и вышла сама (код 1)" || say no "запустилась и вышла сама (код $code)"
grep -q 'Vulkan: недоступен — игра не запустится' "$LOG" 2>/dev/null \
    && say ok "журнал: Vulkan недоступен" || say no "журнал: Vulkan недоступен"
grep -q 'игроку: Игре нужна видеокарта с поддержкой Vulkan 1.1' "$LOG" 2>/dev/null \
    && say ok "игроку — по-русски, как в настройках" || say no "игроку — по-русски, как в настройках"
grep -q 'игроку:' "$LOG" 2>/dev/null && ! grep -q 'окно ошибки не показано' "$LOG" \
    && say ok "окно ошибки показано" || say no "окно ошибки показано"
# Отпечаток сборки (WINDOWS_PRODUCT_AUDIT.md, Н3): без коммита отчёт
# игрока не к чему приложить. Он и в заголовке запуска, и в строке входа.
grep -qE 'Galdhold: запуск, сборка [0-9a-f]{7}' "$LOG" 2>/dev/null \
    && grep -qE 'компьютер \(SDL3\), сборка [0-9a-f]{7}' "$LOG" \
    && say ok "журнал называет коммит сборки" || say no "журнал называет коммит сборки"
if [ "$fail" -ne 0 ]; then
    echo "    вывод программы:"; grep -v '^ALSA' "$OUT/novulkan.txt" | tail -8 | sed 's/^/      /'
    exit 1
fi
