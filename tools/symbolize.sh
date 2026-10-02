#!/usr/bin/env bash
# ============================================================
# Превращает адреса из отчёта о падении в строки исходников.
#
#   ./tools/symbolize.sh журнал.txt
#
# Журнал — текст из буфера обмена (игра кладёт его туда при выходе),
# сохранённый в файл. Без аргумента читается стандартный ввод.
#
# Нужна неурезанная libnative-lib.so той же сборки, что упала: по ней
# считаются смещения. Её ищет в выходе gradle (app/build/intermediates/
# cxx) или берёт из VOXEL_SO — например, libnative-lib-unstripped.so.gz
# из релиза latest-apk, распакованную. Библиотека другой сборки даст
# неверные строки: коммит сборки записан в начале журнала.
# ============================================================
set -u

PROJ="$(cd "$(dirname "$0")/.." && pwd)"

SO="${VOXEL_SO:-}"
if [ -z "$SO" ]; then
    # Самая свежая из собранных gradle (debug и release лежат рядом).
    SO="$(find "$PROJ/app/build/intermediates/cxx" -path '*arm64-v8a*' \
              -name libnative-lib.so -printf '%T@ %p\n' 2>/dev/null |
          sort -rn | head -1 | cut -d' ' -f2-)"
fi
LOG="${1:-}"

C_G='\033[0;32m'; C_Y='\033[1;33m'; C_R='\033[0;31m'; C_0='\033[0m'
err() { printf "${C_R}✗${C_0}  %s\n" "$*" >&2; }

if [ -z "$SO" ] || [ ! -f "$SO" ]; then
    err "Не найдена неурезанная libnative-lib.so${SO:+: $SO}"
    err "Укажите свою: VOXEL_SO=/путь/к/libnative-lib.so $0 <журнал>"
    exit 1
fi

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

printf "${C_G}библиотека:${C_0} %s\n" "$SO"
printf "${C_G}addr2line:${C_0}  %s\n\n" "$A2L"

# Строки отчёта выглядят так:
#   #00  pc 0000000abcd1  /path/libnative-lib.so  someSymbol
resolve() {
    local line="$1" pc obj
    pc="$(printf '%s' "$line"  | sed -n 's/.*pc \([0-9a-f]\{4,\}\).*/\1/p')"
    obj="$(printf '%s' "$line" | sed -n 's/.*pc [0-9a-f]\{4,\}[[:space:]]*\([^[:space:]]*\).*/\1/p')"
    if [ -z "$pc" ]; then
        printf '%s\n' "$line"
        return
    fi
    # Сверяем по имени файла: в отчёте путь такой, каким он был на
    # телефоне, и с путём к нашей копии он не совпадёт никогда.
    case "$(basename "$obj")" in
        "$(basename "$SO")")
            local out
            out="$("$A2L" -C -f -e "$SO" "0x$pc" 2>/dev/null | tr '\n' ' ')"
            if [ -n "$out" ]; then
                printf '%s\n      %s\n' "$line" "$out"
            else
                printf '%s\n' "$line"
            fi
            ;;
        *) printf '%s  (не наша библиотека)\n' "$line" ;;
    esac
}

if [ -n "$LOG" ]; then
    [ -f "$LOG" ] || { err "Журнал не найден: $LOG"; exit 1; }
    exec < "$LOG"
fi

while IFS= read -r line; do
    case "$line" in
        *"  pc "*) resolve "$line" ;;
        *)         printf '%s\n' "$line" ;;
    esac
done
