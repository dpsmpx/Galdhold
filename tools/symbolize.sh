#!/usr/bin/env bash
# ============================================================
# Превращает адреса из отчёта о падении в строки исходников.
#
#   ./tools/symbolize.sh журнал.txt
#
# Журнал — текст из буфера обмена (игра кладёт его туда при выходе) или
# файл журнала из каталога данных; без аргумента читается стандартный
# ввод. Первая строка отчёта — «программа: …, сборка: …»: символы нужны
# ровно той сборки, иначе строки будут неверными.
#
# Кадр отчёта — «#NN  pc <смещение>  <модуль>»; смещение — от начала
# модуля. Модуль решает, чем читать:
#
#   libnative-lib.so (Android) — неурезанная библиотека той же сборки:
#     её ищет в выходе gradle (app/build/intermediates/cxx) или берёт
#     из VOXEL_SO — например, неурезанную из выхода gradle той же
#     сборки, что лежит в ветке apk-build (docs/PROCESS.md, «Сборки
#     для скачивания»);
#   Galdhold.exe (Windows) — символы DWARF той же сборки: VOXEL_DEBUG,
#     а без него — по коммиту из строки «сборка: …» отчёта,
#     <каталог символов>/<коммит>/Galdhold.debug (каталог —
#     VOXEL_SYMBOLS, по умолчанию build/windows/symbols, его пишет
#     tools/windows/build.sh), и только потом последние собранные
#     build/windows/symbols/Galdhold.debug — с предупреждением, если они
#     другой сборки. Адрес в символах — ImageBase образа + смещение; кадры
#     стека — адреса возврата (берётся байт перед ним — строка вызова),
#     кроме кадра упавшей функции за диспетчером исключений: у него, как
#     у строки «@@@» под «место падения», адрес — сама инструкция.
#
# Чужие модули (системные DLL, libc) отмечаются и не разбираются.
# ============================================================
set -u

PROJ="$(cd "$(dirname "$0")/.." && pwd)"
LOG="${1:-}"

C_G='\033[0;32m'; C_Y='\033[1;33m'; C_R='\033[0;31m'; C_0='\033[0m'
err() { printf "${C_R}✗${C_0}  %s\n" "$*" >&2; }

# llvm-addr2line из NDK первым: он знает формат отладочной информации,
# который пишет clang из NDK; addr2line из binutils старых версий — нет.
A2L=""
NDK="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-}}"
if [ -n "$NDK" ]; then
    for cand in "$NDK"/toolchains/llvm/prebuilt/*/bin/llvm-addr2line \
                "$NDK"/toolchains/llvm/prebuilt/*/bin/llvm-symbolizer; do
        [ -x "$cand" ] && { A2L="$cand"; break; }
    done
fi
[ -n "$A2L" ] || A2L="$(command -v llvm-addr2line || command -v addr2line || true)"
if [ -z "$A2L" ]; then
    err "Не найден addr2line. Debian, Ubuntu: apt-get install llvm"
    err "или укажите NDK: ANDROID_NDK_HOME=/путь/к/ndk $0 <журнал>"
    exit 1
fi

# ---- Android: неурезанная библиотека — при первом кадре из неё ----
SO="${VOXEL_SO:-}"
SO_READY=0
need_so() {
    [ "$SO_READY" -eq 1 ] && return 0
    if [ -z "$SO" ]; then
        # Самая свежая из собранных gradle (debug и release лежат рядом).
        SO="$(find "$PROJ/app/build/intermediates/cxx" -path '*arm64-v8a*' \
                  -name libnative-lib.so -printf '%T@ %p\n' 2>/dev/null |
              sort -rn | head -1 | cut -d' ' -f2-)"
    fi
    if [ -z "$SO" ] || [ ! -f "$SO" ]; then
        err "Не найдена неурезанная libnative-lib.so${SO:+: $SO}"
        err "Укажите свою: VOXEL_SO=/путь/к/libnative-lib.so $0 <журнал>"
        exit 1
    fi
    printf "${C_G}библиотека:${C_0} %s\n" "$SO" >&2
    SO_READY=1
}

# ---- Windows: символы образа и его ImageBase ----
SYMBOLS="${VOXEL_SYMBOLS:-$PROJ/build/windows/symbols}"
DBG="${VOXEL_DEBUG:-}"
REPORT_BUILD=""   # коммит из строки «программа: …, сборка: …» отчёта
DBG_READY=0
BASE=0
FAULT=""   # смещение упавшей инструкции (строка «@@@»)
OBJDUMP="$(command -v llvm-objdump || command -v x86_64-w64-mingw32-objdump || true)"
need_dbg() {
    [ "$DBG_READY" -eq 1 ] && return 0
    if [ -z "$DBG" ]; then
        if [ -n "$REPORT_BUILD" ] && [ -f "$SYMBOLS/$REPORT_BUILD/Galdhold.debug" ]; then
            DBG="$SYMBOLS/$REPORT_BUILD/Galdhold.debug"
            # Сборка с неподтверждённого дерева: у одного коммита таких
            # состояний много, а символы лежат только от последнего.
            case "$REPORT_BUILD" in *-грязный)
                printf "${C_Y}!${C_0}  сборка %s — с неподтверждённого дерева: символы от последней такой сборки этого коммита\n" \
                       "$REPORT_BUILD" >&2
                printf "${C_Y}!${C_0}  строки будут неверными, если правки с тех пор менялись\n" >&2 ;;
            esac
        else
            DBG="$SYMBOLS/Galdhold.debug"
            local have=""
            [ -f "$SYMBOLS/Galdhold.debug.build" ] && have="$(cat "$SYMBOLS/Galdhold.debug.build")"
            if [ -n "$REPORT_BUILD" ] && [ "$have" != "$REPORT_BUILD" ]; then
                printf "${C_Y}!${C_0}  символов сборки %s нет в %s — беру последние собранные (%s):\n" \
                       "$REPORT_BUILD" "$SYMBOLS" "${have:-сборка неизвестна}" >&2
                printf "${C_Y}!${C_0}  строки будут неверными, если сборка другая\n" >&2
            fi
        fi
    fi
    if [ ! -f "$DBG" ]; then
        err "Не найдены символы Windows: $DBG"
        err "Сборка: tools/windows/build.sh, или VOXEL_DEBUG=/путь/к/Galdhold.debug $0 <журнал>"
        exit 1
    fi
    [ -n "$OBJDUMP" ] || { err "Не найден llvm-objdump (apt-get install llvm)"; exit 1; }
    local hex
    hex="$("$OBJDUMP" -p "$DBG" 2>/dev/null | awk '/^ImageBase/ {print $2; exit}')"
    if [ -z "$hex" ]; then
        err "В $DBG нет заголовка PE (ImageBase) — это не символы программы Windows"
        exit 1
    fi
    BASE=$((16#$hex))
    printf "${C_G}символы:${C_0}    %s (ImageBase 0x%x)\n" "$DBG" "$BASE" >&2
    DBG_READY=1
}
stem() { local b; b="$(basename "$1")"; printf '%s' "${b%.*}"; }

printf "${C_G}addr2line:${C_0}  %s\n\n" "$A2L" >&2

say() {   # строка отчёта и под ней — разобранное, если есть
    if [ -n "$2" ]; then printf '%s\n      %s\n' "$1" "$2"; else printf '%s\n' "$1"; fi
}

# Строки отчёта:
#   #00  pc 0000000abcd1  /path/libnative-lib.so  someSymbol   (Android)
#   #00  pc 0000000abcd1  Galdhold.exe                          (Windows)
#   @@@  pc 0000000abcd1  Galdhold.exe   — место падения        (Windows)
resolve() {
    local line="$1" pc obj label
    pc="$(printf '%s' "$line"  | sed -n 's/.*pc \([0-9a-f]\{4,\}\).*/\1/p')"
    obj="$(printf '%s' "$line" | sed -n 's/.*pc [0-9a-f]\{4,\}[[:space:]]*\([^[:space:]]*\).*/\1/p')"
    label="$(printf '%s' "$line" | sed -n 's/^[[:space:]]*\([#@][^[:space:]]*\).*/\1/p')"
    if [ -z "$pc" ]; then
        printf '%s\n' "$line"
        return
    fi
    # Сверяем по имени файла: в отчёте путь такой, каким он был на
    # устройстве, и с путём к нашей копии он не совпадёт никогда.
    case "$obj" in
        *.so)
            need_so
            if [ "$(basename "$obj")" = "$(basename "$SO")" ]; then
                say "$line" "$("$A2L" -C -f -e "$SO" "0x$pc" 2>/dev/null | tr '\n' ' ')"
            else
                printf '%s  (не наша библиотека)\n' "$line"
            fi
            ;;
        *.exe|*.EXE)
            need_dbg
            # Имя образа и символов — одно: Galdhold.exe ↔ Galdhold.debug.
            if [ "$(stem "$obj")" = "$(stem "$DBG")" ]; then
                local off=$((16#$pc))
                if [ "$label" = "@@@" ]; then
                    FAULT="$pc"
                elif [ "$pc" != "$FAULT" ] && [ "$off" -gt 0 ]; then
                    off=$((off - 1))
                fi
                say "$line" "$("$A2L" -C -f -e "$DBG" "$(printf '0x%x' $((BASE + off)))" 2>/dev/null | tr '\n' ' ' | sed 's# \./# #')"
            else
                printf '%s  (не наш образ)\n' "$line"
            fi
            ;;
        *) printf '%s  (не наш модуль)\n' "$line" ;;
    esac
}

if [ -n "$LOG" ]; then
    [ -f "$LOG" ] || { err "Журнал не найден: $LOG"; exit 1; }
    exec < "$LOG"
fi

while IFS= read -r line; do
    case "$line" in
        *"  pc "*) resolve "$line" ;;
        *"сборка: "*)
            # «программа: Galdhold, сборка: 1a2b3c4» — чьи символы нужны.
            REPORT_BUILD="$(printf '%s' "$line" | sed -n 's/.*сборка: \([^ ,]*\).*/\1/p')"
            printf '%s\n' "$line" ;;
        *)         printf '%s\n' "$line" ;;
    esac
done
