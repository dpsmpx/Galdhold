#!/usr/bin/env bash
# ============================================================
# tidy.sh — clang-tidy с узким набором (docs/audits/TESTING_AUDIT.md,
# §3, п. 9): bugprone-* и performance-* — ошибки, которые видны статикой
# и которые не ловят ни компилятор с -Wall -Wextra, ни проверки, ни
# санитайзеры (лишняя копия в цикле, сужение в сравнении, перепутанные
# соседние аргументы одного типа, забытый move).
#
#   ./tools/hostcheck/tidy.sh              — все исходники игры и движка
#   ./tools/hostcheck/tidy.sh world/ mobs/ — только эти каталоги src/
#
# Набор и исключения — tools/hostcheck/clang-tidy.yaml: исключена
# проверка — с причиной там же. Находка — провал с кодом 1; список —
# build/tidy/findings.txt. Флаги — те же, что у hostcheck (quick.sh).
# Отдельный ключ, а не шаг полного прогона: около 15 минут на четырёх
# ядрах (run.sh --tidy).
# ============================================================
set -u

PROJ="$(cd "$(dirname "$0")/../.." && pwd)"
SRC_DIR="$PROJ/app/src/main/cpp/src"
TP="$PROJ/third_party"
OUT="$PROJ/build/tidy"
NPROC="$(nproc 2>/dev/null || echo 4)"

TIDY=""
for c in clang-tidy clang-tidy-18 clang-tidy-19 clang-tidy-17; do
    command -v "$c" >/dev/null 2>&1 && { TIDY="$c"; break; }
done
[ -n "$TIDY" ] || { echo "✗ tidy: нет clang-tidy (apt-get install clang-tidy)"; exit 1; }

"$PROJ/tools/deps.sh" glm entt tomlplusplus Vulkan-Headers >/dev/null || exit 1
mkdir -p "$OUT"
rm -f "$OUT"/*.txt

FLAGS=(-std=c++20 -D__ANDROID__ -DVK_USE_PLATFORM_ANDROID_KHR
       -DGLM_FORCE_DEPTH_ZERO_TO_ONE -DGLM_ENABLE_EXPERIMENTAL -DENTT_NO_ETO -DHOSTCHECK=1
       -I "$SRC_DIR" -I "$PROJ/tools/hostcheck/include"
       -isystem "$TP/glm" -isystem "$TP/entt/include"
       -isystem "$TP/tomlplusplus/include" -isystem "$TP/Vulkan-Headers/include"
       -fno-exceptions -fno-rtti)

if [ "$#" -gt 0 ]; then
    mapfile -t FILES < <(for d in "$@"; do (cd "$SRC_DIR" && find "${d%/}" -name '*.cpp'); done \
                         | grep -v '^platform/sdl/' | sort -u)
else
    mapfile -t FILES < <(cd "$SRC_DIR" && find . -name '*.cpp' ! -path './platform/sdl/*' \
                         | sed 's|^\./||' | sort)
fi
echo "tidy: $TIDY, файлов ${#FILES[@]}, -j$NPROC"

# Свои заголовки проверяются вместе с исходниками, чужие (third_party) — нет.
HEADER_FILTER="^$SRC_DIR/.*"
export TIDY SRC_DIR OUT HEADER_FILTER PROJ
printf '%s\n' "${FILES[@]}" | xargs -P "$NPROC" -I{} sh -c '
    f="{}"
    "$TIDY" --quiet --config-file="$PROJ/tools/hostcheck/clang-tidy.yaml" \
        --header-filter="$HEADER_FILTER" "$SRC_DIR/$f" -- "$@" \
        > "$OUT/$(echo "$f" | tr / _).txt" 2>/dev/null || true
' sh "${FLAGS[@]}"

# Находки — строки «файл:строка:столбец: warning|error: … [проверка]»,
# одна находка в заголовке приходит от каждого включившего его
# исходника — считаем её один раз.
# Путь — без «..»: заголовок, включённый из разных каталогов, приходит
# под разными путями.
cat "$OUT"/*.txt 2>/dev/null | grep -E "^/.+:[0-9]+:[0-9]+: (warning|error): .+\[[a-z.-]+(,[a-z.-]+)*\]$" \
    | python3 -c '
import os, sys
root = sys.argv[1] + "/"
for line in sys.stdin:
    path, rest = line.split(":", 1)
    path = os.path.normpath(path)
    print((path[len(root):] if path.startswith(root) else path) + ":" + rest, end="")
' "$PROJ" | sort -u > "$OUT/findings.txt"
N=$(wc -l < "$OUT/findings.txt")
if [ "$N" -gt 0 ]; then
    echo "✗ clang-tidy: находок $N (build/tidy/findings.txt); по проверкам:"
    grep -oE "\[[a-z.-]+(,[a-z.-]+)*\]$" "$OUT/findings.txt" | sort | uniq -c | sort -rn | head -20 | sed 's/^/    /'
    head -15 "$OUT/findings.txt" | sed 's/^/    /'
    exit 1
fi
echo "✓ clang-tidy (bugprone-*, performance-*): находок нет, файлов ${#FILES[@]}"
