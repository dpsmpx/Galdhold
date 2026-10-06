#!/usr/bin/env bash
# ============================================================
# Один ключ мира — один мир на каждой платформе (WINDOWS_PRODUCT_AUDIT.md,
# Н19). Собирает tools/worldhash/worldhash.cpp одними флагами выпуска
# игры (-O2 -ffast-math -fno-finite-math-only) под каждую цель, гоняет и
# сравнивает отпечатки с Linux x86_64.
#
#   tools/worldhash/run.sh [linux] [windows] [arm64]   (по умолчанию —
#                                                       linux windows)
#
#   windows — MinGW-w64 тем же набором, что tools/windows/build.sh, под
#             Wine; libm — статически из MinGW (sin, cos, exp — x87),
#             тот же код, что у игрока;
#   arm64   — clang под aarch64-linux-gnu, под qemu-aarch64 (пакеты
#             qemu-user, libc6-arm64-cross, libstdc++-13-dev-arm64-cross):
#             кодогенерация телефона (FMA), но libm — glibc, а не bionic
#             Android; около полутора минут.
#
# Разошлось — код 1, и для каждой цели — чанки и число разных блоков
# (compare.py по --dump). Вывод — build/worldhash/.
#
# Отпечаток генерации (DECISIONS Р19): вывод Linux x86_64 сверяется с
# записанным в fingerprint.txt вместе с версией генератора
# (world::GENERATOR_VERSION, world/terrain.h). Мир изменился, а версия
# та же, — код 1: подними версию или верни поведение; версию подняли —
# запиши отпечаток заново:
#
#   tools/worldhash/run.sh --record
# ============================================================
set -u
PROJ="$(cd "$(dirname "$0")/../.." && pwd)"
SRC="$PROJ/app/src/main/cpp/src"
TP="$PROJ/third_party"
OUT="$PROJ/build/worldhash"
mkdir -p "$OUT"

RECORD=0
TARGETS=()
for a in "$@"; do
    case "$a" in
        --record) RECORD=1 ;;
        *) TARGETS+=("$a") ;;
    esac
done
[ ${#TARGETS[@]} -eq 0 ] && { [ "$RECORD" -eq 1 ] && TARGETS=(linux) || TARGETS=(linux windows); }
FINGERPRINT="$PROJ/tools/worldhash/fingerprint.txt"

# Флаги — как у игры в выпуске (app/src/main/cpp/CMakeLists.txt,
# tools/desktop/CMakeLists.txt): -ffast-math разрешает слияние a*b+c в
# FMA, и на ARM64 оно происходит.
FLAGS=(-std=c++20 -O2 -ffast-math -fno-finite-math-only -fno-exceptions -fno-rtti -w
       -DGLM_FORCE_DEPTH_ZERO_TO_ONE -DGLM_ENABLE_EXPERIMENTAL
       -I"$SRC" -isystem "$TP/glm")
SOURCES=("$PROJ/tools/worldhash/worldhash.cpp")
for f in chunk block block_types terrain biome noise features slice hydrology landform \
         flora flora_kinds gen_layers; do SOURCES+=("$SRC/world/$f.cpp"); done
for f in crashlog debug_metrics log_ring file_io; do SOURCES+=("$SRC/core/$f.cpp"); done

WINE="$(command -v wine64 || true)"
[ -z "$WINE" ] && [ -x /usr/lib/wine/wine64 ] && WINE=/usr/lib/wine/wine64

build() {   # цель → программа; пусто — собрать нельзя
    case "$1" in
        linux)
            clang++ "${FLAGS[@]}" "${SOURCES[@]}" -lpthread -o "$OUT/worldhash" && echo "$OUT/worldhash" ;;
        windows)
            [ -d /usr/lib/gcc/x86_64-w64-mingw32 ] || { echo "нет MinGW-w64" >&2; return 1; }
            [ -n "$WINE" ] || { echo "нет wine64" >&2; return 1; }
            clang++ --target=x86_64-w64-mingw32 -fuse-ld=lld -static -femulated-tls \
                "${FLAGS[@]}" "${SOURCES[@]}" -lpthread -o "$OUT/worldhash.exe" && echo "$OUT/worldhash.exe" ;;
        arm64)
            command -v qemu-aarch64 >/dev/null || { echo "нет qemu-aarch64" >&2; return 1; }
            [ -d /usr/aarch64-linux-gnu/lib ] || { echo "нет libc6-arm64-cross" >&2; return 1; }
            clang++ --target=aarch64-linux-gnu -fuse-ld=lld "${FLAGS[@]}" "${SOURCES[@]}" \
                -lpthread -o "$OUT/worldhash-arm64" && echo "$OUT/worldhash-arm64" ;;
        *) echo "неизвестная цель $1 (есть linux, windows, arm64)" >&2; return 1 ;;
    esac
}

run() {   # цель программа [доводы…]
    local t="$1" exe="$2"; shift 2
    case "$t" in
        linux)   "$exe" "$@" ;;
        windows) ( cd "$OUT" && WINEPREFIX="$OUT/wineprefix" WINEDEBUG=-all LANG=C.UTF-8 \
                   LC_ALL=C.UTF-8 "$WINE" "./$(basename "$exe")" "$@" 2>/dev/null ) ;;
        arm64)   qemu-aarch64 -L /usr/aarch64-linux-gnu "$exe" "$@" ;;
    esac
}

LINUX="$(build linux)" || { echo "worldhash: Linux не собрался"; exit 1; }
REF="$(run linux "$LINUX")"
echo "linux x86_64:"; printf '%s\n' "$REF" | sed 's/^/  /'
fail=0

# ---- Отпечаток генерации против записанного ----
if [ "$RECORD" -eq 1 ]; then
    printf '%s\n' "$REF" > "$FINGERPRINT"
    echo "  отпечаток записан: tools/worldhash/fingerprint.txt ($(head -1 "$FINGERPRINT"))"
elif [ ! -f "$FINGERPRINT" ]; then
    echo "  FAIL отпечатка нет: tools/worldhash/fingerprint.txt — tools/worldhash/run.sh --record"
    fail=1
else
    WANT="$(cat "$FINGERPRINT")"
    if [ "$REF" = "$WANT" ]; then
        echo "  ok   отпечаток генерации тот же, что записан ($(head -1 "$FINGERPRINT"))"
    elif [ "$(printf '%s\n' "$REF" | head -1)" != "$(head -1 "$FINGERPRINT")" ]; then
        echo "  FAIL версия генератора другая ($(head -1 "$FINGERPRINT") → $(printf '%s\n' "$REF" | head -1)):"
        echo "       запиши отпечаток новой версии — tools/worldhash/run.sh --record"
        fail=1
    else
        echo "  FAIL генерация изменилась, а версия генератора та же ($(head -1 "$FINGERPRINT")):"
        echo "       у того же зерна другой мир — правки игрока легли бы на другую землю"
        echo "       (DECISIONS Р19). Подними GENERATOR_VERSION (world/terrain.h) и запиши"
        echo "       отпечаток (tools/worldhash/run.sh --record) или верни поведение."
        diff <(printf '%s\n' "$WANT") <(printf '%s\n' "$REF") | sed 's/^/       /'
        fail=1
    fi
fi
for t in "${TARGETS[@]}"; do
    [ "$t" = linux ] && continue
    exe="$(build "$t")" || { echo "worldhash: $t не собрался"; fail=1; continue; }
    got="$(run "$t" "$exe" | tr -d '\r')"   # Windows пишет \r\n
    if [ "$got" = "$REF" ]; then
        echo "  ok   $t: мир тот же"
    else
        echo "  FAIL $t: мир другой"
        printf '%s\n' "$got" | sed 's/^/       /'
        rm -rf "$OUT/dump-linux" "$OUT/dump-$t"; mkdir -p "$OUT/dump-linux" "$OUT/dump-$t"
        run linux "$LINUX" --dump "$OUT/dump-linux" >/dev/null
        if [ "$t" = windows ]; then
            run windows "$exe" --dump "dump-$t" >/dev/null
        else
            run "$t" "$exe" --dump "$OUT/dump-$t" >/dev/null
        fi
        python3 "$PROJ/tools/worldhash/compare.py" "$OUT/dump-linux" "$OUT/dump-$t" | sed 's/^/       /'
        fail=1
    fi
done
exit $fail
