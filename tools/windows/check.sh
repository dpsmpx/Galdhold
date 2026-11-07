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
# winepath — отдельной командой, а где её нет (Wine только как
# /usr/lib/wine/wine64), — через сам wine64: иначе проверка значка
# выходила с кодом 127, не дойдя до остальных (28 октября 2026).
WINEPATH_CMD="$(command -v winepath || true)"
winpath() {
    if [ -n "$WINEPATH_CMD" ]; then "$WINEPATH_CMD" -w "$1"
    else "$WINE" winepath -w "$1"; fi
}
[ -f "$TP/zlib/zlib.h" ] || { echo "windows/check: нет third_party/zlib — сначала tools/windows/build.sh"; exit 1; }

echo "==> Сборка проверки..."
rm -rf "$OUT" && mkdir -p "$OUT/obj"
CC="clang --target=x86_64-w64-mingw32"
CXX="clang++ --target=x86_64-w64-mingw32"
for f in adler32 compress crc32 deflate inffast inflate inftrees trees uncompr zutil; do
    $CC -O2 -w -c "$TP/zlib/$f.c" -o "$OUT/obj/z_$f.o"
done
# Флаги — как у игры под Windows (tools/desktop/CMakeLists.txt).
# -g: по символам проверки tools/symbolize.sh разбирает отчёт о нарочном
# падении (группа «падение» ниже) — тем же путём, что отчёт игрока.
$CXX -fuse-ld=lld -static -std=c++20 -O1 -g -femulated-tls -fno-exceptions -fno-rtti \
     -I"$SRC" -isystem "$TP/zlib" -isystem "$TP/glm" \
     "$PROJ/tools/windows/wincheck.cpp" \
     "$SRC"/core/{file_io,crashlog,debug_metrics,det_math,log_ring,shared_dir,frame_pacer,job_system}.cpp \
     "$SRC"/config/{settings,graphics}.cpp \
     "$SRC"/save/{save_file,zlib_util}.cpp \
     "$SRC"/ui/logo_icon.cpp \
     "$OUT"/obj/z_*.o -lpthread -lwinmm -lgdi32 -o "$OUT/wincheck.exe"

echo "==> Под Wine..."
cd "$OUT"
export WINEPREFIX="$OUT/wineprefix" WINEDEBUG=-all LANG=C.UTF-8 LC_ALL=C.UTF-8
"$WINE" ./wincheck.exe 2>/dev/null | grep -v '^\['
EXE_W="$(winpath "$PROJ/build/windows/Galdhold/Galdhold.exe" 2>/dev/null)"
"$WINE" ./wincheck.exe --exe-icon "$EXE_W" 2>/dev/null | grep -v '^\['

EXE="$PROJ/build/windows/Galdhold/Galdhold.exe"
fail=0
say() { if [ "$1" = ok ]; then echo "    ok   $2"; else echo "    FAIL $2"; fail=1; fi; }

# Путь отчёта о падении (WINDOWS_PRODUCT_AUDIT.md, S2: Н4, Н6). Падение
# нарочное — запись по нулевому адресу в crashProbeTarget; журнал
# выключен, как у игрока по умолчанию. Отчёт обязан лечь в каталог с
# кириллицей, назвать сборку и место, а tools/symbolize.sh — назвать по
# нему упавшую функцию: иначе отчёт игрока после выпуска не прочитать.
# Отладчик Wine (winedbg) выключен — падение уходит системе, как у
# игрока без отладчика.
echo
echo "  падение: отчёт в каталоге с кириллицей и разбор адресов"
CRASH_DIR="$OUT/wincheck-данные/Падение"
rm -rf "$CRASH_DIR"
set +e
WINEDLLOVERRIDES="winedbg.exe=d" timeout 120 "$WINE" ./wincheck.exe --crash > "$OUT/crash.txt" 2>&1
code=$?
set -e
REPORT="$CRASH_DIR/wincheck.log"
[ "$code" -ne 0 ] && [ "$code" -ne 124 ] && say ok "программа упала, а не вышла сама (код $code)" \
    || say no "программа упала, а не вышла сама (код $code)"
grep -q 'ПАДЕНИЕ' "$REPORT" 2>/dev/null \
    && say ok "отчёт записан при выключенном журнале" || say no "отчёт записан при выключенном журнале"
grep -q 'программа: WinCheck, сборка: проба-сборки' "$REPORT" 2>/dev/null \
    && say ok "отчёт называет сборку" || say no "отчёт называет сборку"
grep -q 'ACCESS_VIOLATION' "$REPORT" 2>/dev/null && grep -q 'последний этап запуска: нарочное падение' "$REPORT" \
    && say ok "причина и этап" || say no "причина и этап"
SYM="$(VOXEL_DEBUG="$OUT/wincheck.exe" "$PROJ/tools/symbolize.sh" "$REPORT" 2>/dev/null || true)"
printf '%s\n' "$SYM" | grep -A1 '@@@' | grep -q 'crashProbeTarget' \
    && say ok "symbolize.sh называет упавшую функцию: crashProbeTarget" \
    || say no "symbolize.sh называет упавшую функцию: crashProbeTarget"
printf '%s\n' "$SYM" | grep -A1 '@@@' | grep -q 'wincheck.cpp:' \
    && say ok "и строку исходника" || say no "и строку исходника"
# Стек проходит через диспетчер исключений к упавшей функции и дальше к
# вызвавшей её — по нему видно, откуда пришли.
printf '%s\n' "$SYM" | grep -A1 '^  #' | grep -q 'crashProbe(' \
    && say ok "стек доходит до вызвавшей функции" || say no "стек доходит до вызвавшей функции"
grep -q 'pc ffff' "$REPORT" \
    && say no "в стеке нет мусорных кадров" || say ok "в стеке нет мусорных кадров"
if [ "$fail" -ne 0 ]; then
    echo "    отчёт:"; sed 's/^/      /' "$REPORT" 2>/dev/null | tail -20
    echo "    разбор:"; printf '%s\n' "$SYM" | tail -12 | sed 's/^/      /'
    exit 1
fi

# Состав архива: программа, уведомления, ассеты — и ничего лишнего
# (символов, журналов, настроек); шейдеров ровно столько, сколько
# исходников. Пути внутри программы — от корня репозитория: путь машины
# сборки (с именем пользователя) игроку не уходит.
echo
echo "  архив Windows: состав и пути"
ZIP="$PROJ/build/windows/Galdhold-windows.zip"
SHADERS=$(ls "$PROJ"/app/src/main/cpp/shaders/*.vert "$PROJ"/app/src/main/cpp/shaders/*.frag | wc -l)
if python3 - "$ZIP" "$SHADERS" <<'PY'
import sys, zipfile
names = zipfile.ZipFile(sys.argv[1]).namelist()
spv = [n for n in names if n.startswith('Galdhold/assets/shaders/') and n.endswith('.spv')]
bad = [n for n in names if not (n in ('Galdhold/Galdhold.exe', 'Galdhold/THIRD_PARTY_NOTICES.txt',
                                      'Galdhold/assets/THIRD_PARTY_NOTICES.txt')
                                or n in spv
                                or (n.startswith('Galdhold/assets/content/') and n.endswith('.toml')))]
ok = 'Galdhold/Galdhold.exe' in names and len(spv) == int(sys.argv[2]) and not bad
if bad: print('      лишнее: ' + ', '.join(bad[:5]))
sys.exit(0 if ok else 1)
PY
then say ok "программа, уведомления, ${SHADERS} шейдеров, контент — и ничего лишнего"
else say no "программа, уведомления, ${SHADERS} шейдеров, контент — и ничего лишнего"; fi
# grep -a, а не strings: путь с кириллицей strings разорвал бы.
{ [ -f "$EXE" ] && ! grep -a -q -F "$PROJ/" "$EXE"; } \
    && say ok "в программе нет пути машины сборки" || say no "в программе нет пути машины сборки"
llvm-readobj --file-headers "$EXE" | grep -q 'TimeDateStamp: .*(0x0)' \
    && say ok "в заголовке PE нет метки времени — сборка воспроизводима" \
    || say no "в заголовке PE нет метки времени — сборка воспроизводима"

# Символы по коммиту сборки (S3): отчёт о падении называет сборку, и
# tools/symbolize.sh без подсказок берёт символы ровно её.
BUILD="$(cat "$PROJ/build/windows/symbols/Galdhold.debug.build" 2>/dev/null || true)"
# awk дочитывает вывод до конца: выйди он на первой строке — llvm-nm
# получит обрыв трубы и выйдет с кодом 74, а pipefail выше уронит весь
# скрипт (1 ноября 2026, проверка перед вливанием PR #218).
MAIN_VA="$(llvm-nm "$PROJ/build/windows/symbols/Galdhold.debug" 2>/dev/null | awk '$3 == "main" && !f {print $1; f=1}')"
if [ -n "$BUILD" ] && [ -n "$MAIN_VA" ] && [ -f "$PROJ/build/windows/symbols/$BUILD/Galdhold.debug" ]; then
    RVA=$(( 16#$MAIN_VA - 0x140000000 + 4 ))
    printf 'программа: Galdhold, сборка: %s\nместо падения:\n  @@@  pc %012x  Galdhold.exe\n' "$BUILD" "$RVA" \
        > "$OUT/report-probe.txt"
    VOXEL_SYMBOLS="$PROJ/build/windows/symbols" "$PROJ/tools/symbolize.sh" "$OUT/report-probe.txt" 2>"$OUT/report-probe.err" \
        | grep -A1 '@@@' | grep -qE '^ +main app/src/main/cpp/src/main\.cpp:[0-9]+' \
        && ! grep -q 'символов сборки' "$OUT/report-probe.err" \
        && say ok "symbolize.sh берёт символы сборки $BUILD по отчёту, строка — от корня репозитория" \
        || say no "symbolize.sh берёт символы сборки $BUILD по отчёту, строка — от корня репозитория"
else
    say no "символы сборки лежат под её коммитом (symbols/<коммит>/Galdhold.debug)"
fi

# Версии того, что уходит в программу статически, — те, что названы в
# уведомлениях и docs/PROVENANCE.md (Р16 аудита): новый образ или пакеты
# сменили бы их молча.
MGW_H=/usr/share/mingw-w64/include/_mingw_mac.h
MGW_V="$(awk '/define __MINGW64_VERSION_(MAJOR|MINOR|BUGFIX)/ {v = v (v ? "." : "") $3} END {print v}' "$MGW_H" 2>/dev/null)"
GCC_V="$(x86_64-w64-mingw32-g++-posix -dumpversion 2>/dev/null | cut -d. -f1 | cut -d- -f1)"
if [ -n "$MGW_V" ] && grep -q "рантайм MinGW-w64 | $MGW_V," "$PROJ/docs/PROVENANCE.md" &&
   [ -n "$GCC_V" ] && grep -q "libstdc++ и libgcc | GCC $GCC_V," "$PROJ/docs/PROVENANCE.md"; then
    say ok "MinGW-w64 $MGW_V и GCC $GCC_V — те, что названы в PROVENANCE.md"
else
    say no "MinGW-w64 ${MGW_V:-?} и GCC ${GCC_V:-?} — те, что названы в PROVENANCE.md (обновите его и уведомления)"
fi

# Сведения о версии (Н16): ресурс VERSIONINFO с версией ГГГГ.ММ.ДД.N
# по коммиту — та же, что у APK (cmake/version.cmake, CLAUDE.md, «Версия
# игры»). Значок файла — единственная картинка в программе (решение
# автора 25 октября 2026): ресурс ICON из вектора монограммы; что его
# пиксели — вектор, сверяет wincheck --exe-icon выше. Других картинок
# (BITMAP) нет.
echo
echo "  сведения о версии в программе"
EXE_V="$PROJ/build/windows/Galdhold/Galdhold.exe"
RES="$(llvm-readobj --coff-resources "$EXE_V" 2>/dev/null || true)"
WANT_V="$(cmake -DSRC="$PROJ" -P "$PROJ/app/src/main/cpp/cmake/version.cmake" 2>/dev/null | cut -d' ' -f1)"
# grep — из строки, а не из канала: с пикселями значка список длинный,
# grep -q закрывает канал на первой находке, и printf под pipefail
# падает от SIGPIPE (код 141) — находка читалась бы как её отсутствие.
grep -q 'Type: VERSIONINFO' <<<"$RES" \
    && say ok "ресурс VERSIONINFO есть" || say no "ресурс VERSIONINFO есть"
grep -q 'Type: GROUP_ICON' <<<"$RES" && grep -q 'Type: ICON' <<<"$RES" \
    && say ok "значок программы в ресурсах есть" || say no "значок программы в ресурсах есть"
grep -q 'Type: BITMAP' <<<"$RES" \
    && say no "других картинок в ресурсах нет" || say ok "других картинок в ресурсах нет"
# Строки ресурса — UTF-16.
if [ -n "$WANT_V" ] && python3 -c "import sys; sys.exit(0 if ('ProductVersion'.encode('utf-16-le') in open(sys.argv[1],'rb').read() and sys.argv[2].encode('utf-16-le') in open(sys.argv[1],'rb').read()) else 1)" "$EXE_V" "$WANT_V"; then
    say ok "версия $WANT_V — по коммиту, как у APK"
else
    say no "версия ${WANT_V:-?} — по коммиту, как у APK"
fi

# Один ключ мира — один мир на Windows и Linux (WINDOWS_PRODUCT_AUDIT.md,
# Н19): сохранение — правки поверх генерации по зерну, и мир с другой
# землёй принял бы их мимо. Генерация — той же программой, одними
# флагами выпуска; libm MinGW — статически, тот же код, что у игрока.
echo
echo "  один мир на Windows и Linux"
if "$PROJ/tools/worldhash/run.sh" linux windows > "$OUT/worldhash.txt" 2>&1; then
    say ok "отпечаток генерации под Wine равен отпечатку на Linux ($(grep -m1 'итог' "$OUT/worldhash.txt" | sed 's/^ *//'))"
else
    say no "отпечаток генерации под Wine равен отпечатку на Linux"
    sed 's/^/      /' "$OUT/worldhash.txt" | tail -20
    exit 1
fi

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
[ "$code" -eq 1 ] && say ok "запустилась и вышла сама (код 1)" || say no "запустилась и вышла сама (код $code)"
grep -q 'Vulkan: недоступен — игра не запустится' "$LOG" 2>/dev/null \
    && say ok "журнал: Vulkan недоступен" || say no "журнал: Vulkan недоступен"
grep -q 'игроку: Игре нужна видеокарта с поддержкой Vulkan 1.1' "$LOG" 2>/dev/null \
    && say ok "игроку — по-русски, как в настройках" || say no "игроку — по-русски, как в настройках"
grep -q 'игроку:' "$LOG" 2>/dev/null && ! grep -q 'окно ошибки не показано' "$LOG" \
    && say ok "окно ошибки показано" || say no "окно ошибки показано"
# Отпечаток сборки (WINDOWS_PRODUCT_AUDIT.md, Н3): без коммита отчёт
# игрока не к чему приложить. Он и в заголовке запуска — «Galdhold
# <версия>, сборка <коммит>: запуск» (crash::identity), — и в строке входа.
grep -qE 'Galdhold [0-9]{4}\.[0-9]{2}\.[0-9]{2}\.[0-9]+, сборка [0-9a-f]{7}[0-9a-f]*: запуск' "$LOG" 2>/dev/null \
    && grep -qE 'компьютер \(SDL3\), сборка [0-9a-f]{7}' "$LOG" \
    && say ok "журнал называет коммит сборки" || say no "журнал называет коммит сборки"
if [ "$fail" -ne 0 ]; then
    echo "    вывод программы:"; grep -v '^ALSA' "$OUT/novulkan.txt" | tail -8 | sed 's/^/      /'
    exit 1
fi
