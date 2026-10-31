#!/usr/bin/env bash
# ============================================================
# Один ключ мира — один мир на каждой платформе (DECISIONS Р2,
# docs/WORLD_GENERATION.md §9б). Собирает tools/worldhash/worldhash.cpp
# одними флагами выпуска игры (-O2 -ffast-math -fno-finite-math-only
# -ffp-contract=off; компоновка без -ffast-math, то есть без crtfastmath)
# под каждую цель, гоняет
# и сравнивает отпечатки с Linux x86_64. Его зовёт шаг hostcheck «Один
# мир» со всеми целями, набор которых есть.
#
#   tools/worldhash/run.sh [linux] [windows] [arm64]   (по умолчанию —
#                                                       linux windows)
#
#   windows — MinGW-w64 тем же набором, что tools/windows/build.sh, под
#             Wine;
#   arm64   — clang под aarch64-linux-gnu, под qemu-aarch64 (пакеты
#             qemu-user, libc6-arm64-cross, libstdc++-13-dev-arm64-cross):
#             кодогенерация телефона, где FMA есть всегда; стандартная
#             библиотека — libstdc++ и glibc, а не libc++ и bionic
#             Android: генератор не зовёт libm, так что это не важно;
#             около полутора минут.
#
# Разошлось — код 1, и для каждой цели — чанки и число разных блоков
# (compare.py по --dump). Вывод — build/worldhash/.
# ============================================================
set -u
PROJ="$(cd "$(dirname "$0")/../.." && pwd)"
SRC="$PROJ/app/src/main/cpp/src"
TP="$PROJ/third_party"
OUT="$PROJ/build/worldhash"
mkdir -p "$OUT"

TARGETS=("$@")
[ ${#TARGETS[@]} -eq 0 ] && TARGETS=(linux windows)

# Флаги — как у игры в выпуске (app/src/main/cpp/CMakeLists.txt,
# tools/desktop/CMakeLists.txt), вместе с -ffp-contract=off: без него
# -ffast-math сливает a*b+c в FMA, и на ARM64 это меняло мир.
# Компоновка — отдельно и без -ffast-math (LINK): с ним драйвер clang
# подключает crtfastmath, и программа шла бы со сбросом денормалов в
# ноль (FTZ/DAZ), которого у телефона нет (библиотеку Android clang
# компонует без него); worldhash.cpp сам проверяет это при запуске.
FLAGS=(-std=c++20 -O2 -ffast-math -fno-finite-math-only -ffp-contract=off -fno-exceptions -fno-rtti -w
       -DGLM_FORCE_DEPTH_ZERO_TO_ONE -DGLM_ENABLE_EXPERIMENTAL
       -I"$SRC" -isystem "$TP/glm")
SOURCES=("$PROJ/tools/worldhash/worldhash.cpp")
for f in chunk block_light voxel_layers block block_types terrain biome noise features earthworks building_plan dungeon interiors slice story_sites hydrology landform \
         flora flora_kinds gen_layers spawn start_marker; do SOURCES+=("$SRC/world/$f.cpp"); done
for f in crashlog debug_metrics det_math log_ring file_io; do SOURCES+=("$SRC/core/$f.cpp"); done

WINE="$(command -v wine64 || true)"
[ -z "$WINE" ] && [ -x /usr/lib/wine/wine64 ] && WINE=/usr/lib/wine/wine64

LINK=(-fno-fast-math -lpthread)

# compile ЦЕЛЬ ДОВОДЫ_CLANG… — объекты в $OUT/obj-ЦЕЛЬ, флагами игры.
compile() {
    local t="$1"; shift
    local dir="$OUT/obj-$t"
    rm -rf "$dir" && mkdir -p "$dir"
    ( cd "$dir" && clang++ "$@" "${FLAGS[@]}" -c "${SOURCES[@]}" ) || return 1
    echo "$dir"
}

build() {   # цель → программа; пусто — собрать нельзя
    local obj
    case "$1" in
        linux)
            obj="$(compile linux)" || return 1
            clang++ "$obj"/*.o "${LINK[@]}" -o "$OUT/worldhash" && echo "$OUT/worldhash" ;;
        windows)
            [ -d /usr/lib/gcc/x86_64-w64-mingw32 ] || { echo "нет MinGW-w64" >&2; return 1; }
            [ -n "$WINE" ] || { echo "нет wine64" >&2; return 1; }
            obj="$(compile windows --target=x86_64-w64-mingw32 -femulated-tls)" || return 1
            clang++ --target=x86_64-w64-mingw32 -fuse-ld=lld -static -femulated-tls \
                "$obj"/*.o "${LINK[@]}" -o "$OUT/worldhash.exe" && echo "$OUT/worldhash.exe" ;;
        arm64)
            command -v qemu-aarch64 >/dev/null || { echo "нет qemu-aarch64" >&2; return 1; }
            [ -d /usr/aarch64-linux-gnu/lib ] || { echo "нет libc6-arm64-cross" >&2; return 1; }
            obj="$(compile arm64 --target=aarch64-linux-gnu)" || return 1
            clang++ --target=aarch64-linux-gnu -fuse-ld=lld "$obj"/*.o "${LINK[@]}" \
                -o "$OUT/worldhash-arm64" && echo "$OUT/worldhash-arm64" ;;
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
