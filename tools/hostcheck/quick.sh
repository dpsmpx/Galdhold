#!/usr/bin/env bash
# ============================================================
# quick.sh — целевая проверка (CLAUDE.md, «Когда проверки»):
# пересобрать только изменённое и прогнать только нужные проверки.
#
#   ./tools/hostcheck/quick.sh Settlement VoxelReader
#        — проверки игры, в чьём имени есть любая из подстрок
#   ./tools/hostcheck/quick.sh --engine ChunkPool
#        — то же для проверок движка: собираются и линкуются только
#          исходники движка (cmake/engine_sources.cmake, Р1), без игры
#   ./tools/hostcheck/quick.sh --build
#        — только сборка, без прогона
#   ./tools/hostcheck/quick.sh --tools
#        — сборка и инструменты (bench, uishot, soak…) с текущим кодом
#          игры, без прогона (link_tools.sh)
#   ./tools/hostcheck/quick.sh --strict …
#        — предупреждения в исходниках — ошибка, как у hostcheck
#   ./tools/hostcheck/quick.sh --sanitize …
#        — то же под AddressSanitizer и UndefinedBehaviorSanitizer
#          (sanitize.sh): свои объекты в build/quick-san, любая
#          найденная ошибка — провал
#   ./tools/hostcheck/quick.sh --tsan …
#        — то же под ThreadSanitizer (гонки потоков, sanitize.sh): свои
#          объекты в build/quick-tsan; с --sanitize не сочетается —
#          TSan и ASan в одной программе не живут
#   ./tools/hostcheck/quick.sh --coverage …
#        — то же с замером покрытия (llvm-cov): свои объекты в
#          build/quick-cov; после прогона — отчёт coverage.py в
#          build/coverage/<игра|движок>: итог по подсистемам и функции,
#          ни разу не исполненные проверками. Порога нет — отчёт
#          показывает слепые зоны, а не валит прогон
#   ./tools/hostcheck/quick.sh --fuzz
#        — цель фаззинга загрузчика сохранений и разбора TOML
#          (tools/fuzz): объекты игры под санитайзерами и с покрытием
#          для libFuzzer — свои, в build/quick-fuzz; только сборка,
#          прогон — tools/fuzz/run.sh
#   ./tools/hostcheck/quick.sh            — все проверки игры
#   ./tools/hostcheck/quick.sh --brief …  — с любым из ключей выше:
#        журнал — в build/logs, на экран — итог (brief.py)
#
# Объекты — свои (build/quick) и с зависимостями от заголовков:
# пересобирается только то, чьи исходник или заголовки новее объекта.
# Первый запуск — как компиляция hostcheck. Флаги те же, что у
# hostcheck. Полный hostcheck это не заменяет: статических проверок,
# полигона, шейдеров и кадров Vulkan здесь нет.
# ============================================================
set -u

PROJ="$(cd "$(dirname "$0")/../.." && pwd)"
SRC_DIR="$PROJ/app/src/main/cpp/src"
TP="$PROJ/third_party"
OUT="$PROJ/build/quick"
CXX="${CXX:-clang++}"
NPROC="$(nproc 2>/dev/null || echo 4)"

ENGINE=0
BUILD_ONLY=0
TOOLS=0
STRICT=0
SANITIZE=0
TSAN=0
COVERAGE=0
FUZZ=0
BRIEF=0
ARGS=()
FILTER=()
for arg in "$@"; do
    case "$arg" in
        --engine) ENGINE=1 ;;
        --build)  BUILD_ONLY=1 ;;
        --tools)  TOOLS=1; BUILD_ONLY=1 ;;
        --strict) STRICT=1 ;;
        --sanitize) SANITIZE=1 ;;
        --tsan)   TSAN=1 ;;
        --coverage) COVERAGE=1 ;;
        --fuzz)   SANITIZE=1; FUZZ=1; BUILD_ONLY=1 ;;
        --brief)  BRIEF=1; continue ;;
        --*) echo "quick: неизвестный ключ $arg (есть --engine, --build, --tools, --strict, --sanitize, --tsan, --coverage, --fuzz, --brief)"; exit 2 ;;
        *) FILTER+=("$arg") ;;
    esac
    ARGS+=("$arg")
done
# Тот же запуск без --brief — под brief.py.
[ "$BRIEF" -eq 1 ] && exec python3 "$PROJ/tools/hostcheck/brief.py" quick "$PROJ/tools/hostcheck/quick.sh" "${ARGS[@]}"

# Инструменты линкуются без рантайма санитайзеров (link_tools.sh).
if [ "$SANITIZE" -eq 1 ] && [ "$TOOLS" -eq 1 ]; then
    echo "quick: --tools не сочетается с --sanitize"; exit 2
fi
# TSan не живёт в одной программе с ASan, а инструменты линкуются без
# рантайма санитайзеров.
if [ "$TSAN" -eq 1 ] && { [ "$SANITIZE" -eq 1 ] || [ "$TOOLS" -eq 1 ]; }; then
    echo "quick: --tsan не сочетается с --sanitize, --fuzz и --tools"; exit 2
fi
# Покрытие меряется на обычной сборке: санитайзеры меняют ветви кода, а
# инструменты и фаззер — не проверки.
if [ "$COVERAGE" -eq 1 ] && { [ "$SANITIZE" -eq 1 ] || [ "$TSAN" -eq 1 ] || [ "$TOOLS" -eq 1 ]; }; then
    echo "quick: --coverage не сочетается с --sanitize, --tsan, --fuzz и --tools"; exit 2
fi
# Инструменты (bench, soak, uishot) линкуются с объектами игры, а с
# --engine собирается один движок.
if [ "$ENGINE" -eq 1 ] && [ "$TOOLS" -eq 1 ]; then
    echo "quick: --tools не сочетается с --engine"; exit 2
fi

"$PROJ/tools/deps.sh" glm entt tomlplusplus Vulkan-Headers || exit 1

FLAGS=(-std=c++20 -O1 -g0
       -D__ANDROID__ -DVK_USE_PLATFORM_ANDROID_KHR
       -DGLM_FORCE_DEPTH_ZERO_TO_ONE -DGLM_ENABLE_EXPERIMENTAL -DENTT_NO_ETO -DHOSTCHECK=1
       -I "$SRC_DIR" -I "$PROJ/tools/hostcheck/include"
       -isystem "$TP/glm" -isystem "$TP/entt/include"
       -isystem "$TP/tomlplusplus/include" -isystem "$TP/Vulkan-Headers/include")
# Исходники игры и движка — с теми же предупреждениями, что у hostcheck.
SRC_FLAGS=(-fPIC -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers
           -fno-exceptions -fno-rtti)
# Под санитайзерами — свои объекты: с обычными их не смешать.
LINK_FLAGS=()
if [ "$SANITIZE" -eq 1 ]; then
    . "$PROJ/tools/hostcheck/sanitize.sh"
    OUT="$PROJ/build/quick-san"
    FLAGS+=("${SAN_FLAGS[@]}")
    LINK_FLAGS=("${SAN_FLAGS[@]}")
fi
if [ "$TSAN" -eq 1 ]; then
    . "$PROJ/tools/hostcheck/sanitize.sh"
    OUT="$PROJ/build/quick-tsan"
    FLAGS+=("${TSAN_FLAGS[@]}")
    LINK_FLAGS=("${TSAN_FLAGS[@]}")
fi
# Покрытие: счётчики областей кода в каждом объекте — свои объекты, с
# обычными их не смешать.
if [ "$COVERAGE" -eq 1 ]; then
    OUT="$PROJ/build/quick-cov"
    # HOSTCHECK_COVERAGE — проверкам: сборка медленная, ждать дольше
    # (SLOW_BUILD, tests_common.h).
    FLAGS+=(-fprofile-instr-generate -fcoverage-mapping -DHOSTCHECK_COVERAGE=1)
    LINK_FLAGS=(-fprofile-instr-generate)
fi
# Фаззинг: те же санитайзеры и покрытие для libFuzzer во всех объектах —
# без него фаззер не видит ветвей разборщиков и мутирует вслепую.
if [ "$FUZZ" -eq 1 ]; then
    [ "$ENGINE" -eq 0 ] && [ "$TOOLS" -eq 0 ] || {
        echo "quick: --fuzz не сочетается с --engine и --tools"; exit 2; }
    OUT="$PROJ/build/quick-fuzz"
    FLAGS+=(-fsanitize=fuzzer-no-link)
fi

# Объекты собраны с другими флагами (сменился sanitize.sh или эти
# списки) — они не годятся, а по датам исходников этого не видно.
FLAGS_SIG="$(printf '%s\n' "${FLAGS[@]}" "${SRC_FLAGS[@]}" | sed "s|$PROJ|.|g" | cksum)"
if [ -f "$OUT/flags.sig" ] && [ "$(cat "$OUT/flags.sig")" != "$FLAGS_SIG" ]; then
    echo "quick: флаги сборки сменились — объекты собираются заново"
    rm -rf "$OUT/obj" "$OUT/tests-obj"
fi
mkdir -p "$OUT/obj" "$OUT/tests-obj"
printf '%s' "$FLAGS_SIG" > "$OUT/flags.sig"
# Санитайзер ловит и останавливает — до сборки, а не после зелёного
# прогона вхолостую (sanitize.sh).
if [ "$SANITIZE" -eq 1 ]; then
    sanitizer_probe "$OUT" || exit 1
fi
if [ "$TSAN" -eq 1 ]; then
    tsan_probe "$OUT" || exit 1
fi

# Нужна ли пересборка: нет объекта, нет списка зависимостей или
# что-то из списка новее объекта. Заголовков third_party в списке нет
# (-isystem, а -MMD системные не пишет); их содержимое задают коммиты
# в tools/deps.sh и правки tools/patches — по ним и сверяемся.
stale() {
    local obj="$1" dep="${1%.o}.d" f
    [ -f "$obj" ] && [ -f "$dep" ] || return 0
    for f in $(sed -e 's/\\$//' -e 's/^[^:]*://' "$dep") "$PROJ"/tools/deps.sh "$PROJ"/tools/patches/*.patch; do
        [ "$f" -nt "$obj" ] && return 0
    done
    return 1
}

# compile <объект> <исходник> <флаги...>
compile() {
    local obj="$1" src="$2"; shift 2
    if "$CXX" "${FLAGS[@]}" "$@" -MMD -MF "${obj%.o}.d" -c -o "$obj" "$src" \
            2> "${obj%.o}.err"; then
        [ -s "${obj%.o}.err" ] && cat "${obj%.o}.err"
        return 0
    fi
    cat "${obj%.o}.err"
    rm -f "$obj"
    echo "$src" >> "$OUT/failed.txt"
}

# Исходники: с --engine — только движок, тем же списком и разбором, что
# у hostcheck.sh (cmake/engine_sources.cmake): проверки движка не собираются и
# не линкуются с игрой (Р1). Иначе — всё, кроме платформы компьютера.
if [ "$ENGINE" -eq 1 ]; then
    mapfile -t SRC_LIST < <(sed 's/#.*//' "$SRC_DIR/../cmake/engine_sources.cmake" \
        | grep -oE 'src/[A-Za-z0-9_/.-]+\.cpp' | grep -v '^src/platform/sdl/' \
        | sed 's|^src/||' | sort)
else
    mapfile -t SRC_LIST < <(cd "$SRC_DIR" && find . -name '*.cpp' ! -path './platform/sdl/*' \
        | sed 's|^\./||' | sort)
fi
obj_of() { echo "$OUT/obj/$(echo "${1%.cpp}" | tr '/' '_').o"; }
SRC_OBJS=()
for f in "${SRC_LIST[@]}"; do SRC_OBJS+=("$(obj_of "$f")"); done

rm -f "$OUT/failed.txt"
JOBS=()
for f in "${SRC_LIST[@]}"; do
    obj="$(obj_of "$f")"
    stale "$obj" && JOBS+=("$obj|$SRC_DIR/$f|src")
done
if [ "$ENGINE" -eq 1 ]; then
    obj="$OUT/tests-obj/engine_tests.o"
    stale "$obj" && JOBS+=("$obj|$PROJ/tools/hostcheck/engine_tests.cpp|etest")
elif [ "$FUZZ" -eq 0 ]; then
    for f in "$PROJ"/tools/hostcheck/tests_*.cpp; do
        obj="$OUT/tests-obj/$(basename "${f%.cpp}").o"
        stale "$obj" && JOBS+=("$obj|$f|test")
    done
fi

echo "quick: пересобрать ${#JOBS[@]} файлов (-j$NPROC)"
running=0
for j in "${JOBS[@]}"; do
    IFS='|' read -r obj src kind <<< "$j"
    case "$kind" in
        # Проверки движка — как у hostcheck: без исключений и RTTI.
        src|etest) compile "$obj" "$src" "${SRC_FLAGS[@]}" & ;;
        *)         compile "$obj" "$src" & ;;
    esac
    running=$((running+1))
    if [ "$running" -ge "$NPROC" ]; then wait -n 2>/dev/null || wait; running=$((running-1)); fi
done
wait
if [ -s "$OUT/failed.txt" ]; then
    echo "✗ не скомпилировалось: $(sort -u "$OUT/failed.txt" | tr '\n' ' ')"
    exit 1
fi
# Предупреждения: у каждого объекта свой .err от последней компиляции,
# поэтому видны и те, что появились в прошлый, не строгий запуск.
if [ "$STRICT" -eq 1 ]; then
    WARNED=$(grep -l "warning:" "${SRC_OBJS[@]/%.o/.err}" 2>/dev/null)
    if [ -n "$WARNED" ]; then
        grep -h "warning:" $WARNED | head -20 | sed 's/^/    /'
        echo "✗ Предупреждения считаются ошибкой, как у hostcheck: $(echo "$WARNED" | wc -l) файлов"
        exit 1
    fi
fi

# Заглушки символов Vulkan и Android — те же, что у hostcheck.
# В каталоге объектов, как у hostcheck: uishot берёт их оттуда же
# (UISHOT_OBJ=build/quick/obj).
if [ ! -f "$OUT/obj/_stubs.o" ] || [ "$PROJ/tools/hostcheck/stubs.c" -nt "$OUT/obj/_stubs.o" ]; then
    "${CC:-clang}" -c -fPIC -O0 -o "$OUT/obj/_stubs.o" "$PROJ/tools/hostcheck/stubs.c" \
        -I "$PROJ/tools/hostcheck/include" -isystem "$TP/Vulkan-Headers/include" \
        -DVK_USE_PLATFORM_ANDROID_KHR || exit 1
fi

# Под TSan — переходник clock-захватов rwlock (tsan_clocklock.c): TSan из
# LLVM 18 их не видит и принимает ожидание в ~VoxelWorld за гонку.
EXTRA_OBJS=()
if [ "$TSAN" -eq 1 ]; then
    if [ ! -f "$OUT/obj/_tsan_clocklock.o" ] ||
       [ "$PROJ/tools/hostcheck/tsan_clocklock.c" -nt "$OUT/obj/_tsan_clocklock.o" ]; then
        "${CC:-clang}" -c -fPIC -O1 -o "$OUT/obj/_tsan_clocklock.o" \
            "$PROJ/tools/hostcheck/tsan_clocklock.c" || exit 1
    fi
    EXTRA_OBJS=("$OUT/obj/_tsan_clocklock.o")
fi

if [ "$FUZZ" -eq 1 ]; then
    # Цель фаззинга вместо проверок: main у libFuzzer.
    BIN="$OUT/fuzz_save"
    compile "$OUT/tests-obj/fuzz_save.o" "$PROJ/tools/fuzz/fuzz_save.cpp" "${SRC_FLAGS[@]}"
    [ -s "$OUT/failed.txt" ] && { echo "✗ не скомпилировалось: tools/fuzz/fuzz_save.cpp"; exit 1; }
    TEST_OBJS=("$OUT/tests-obj/fuzz_save.o")
    LINK_FLAGS+=(-fsanitize=fuzzer)
elif [ "$ENGINE" -eq 1 ]; then
    BIN="$OUT/engine_tests"
    TEST_OBJS=("$OUT/tests-obj/engine_tests.o")
else
    BIN="$OUT/tests"
    # По исходникам, а не маской *.o: объект удалённого файла проверок
    # в сборку не попадёт.
    TEST_OBJS=()
    for f in "$PROJ"/tools/hostcheck/tests_*.cpp; do
        TEST_OBJS+=("$OUT/tests-obj/$(basename "${f%.cpp}").o")
    done
fi
"$CXX" "${LINK_FLAGS[@]}" -o "$BIN" "${TEST_OBJS[@]}" "${SRC_OBJS[@]}" "$OUT/obj/_stubs.o" "${EXTRA_OBJS[@]}" \
        -lz -lpthread -ldl || {
    echo "✗ не слинковалось"; exit 1; }
# Под санитайзерами — каждый объект правда инструментирован.
if [ "$SANITIZE" -eq 1 ]; then
    sanitizer_check_objects "$BIN" "${TEST_OBJS[@]}" "${SRC_OBJS[@]}" || exit 1
fi
if [ "$TSAN" -eq 1 ]; then
    tsan_check_objects "${TEST_OBJS[@]}" "${SRC_OBJS[@]}" || exit 1
fi
echo "✓ собрано: $BIN"
if [ "$TOOLS" -eq 1 ]; then
    "$PROJ/tools/hostcheck/link_tools.sh" "$OUT/obj" "" "$OUT/tools" || exit 1
fi
[ "$BUILD_ONLY" -eq 1 ] && exit 0

# Проверки пишут временные файлы в build/hostcheck (у hostcheck.sh это $OUT):
# в свежей рабочей копии его нет, и проверки журнала, буфера обмена и
# файла сохранения падали бы на первом же прогоне.
mkdir -p "$PROJ/build/hostcheck"
if [ "$COVERAGE" -eq 1 ]; then
    # Счётчики — в свой каталог; старые удаляются, иначе отчёт сложил бы
    # прошлый прогон с этим. Доля тестов игры (HOSTCHECK_SHARD=k/n) после
    # первой их хранит: отчёт последней доли — по всем долям. Отчёт
    # пишется и при упавшей проверке — по ней тоже видно, что
    # исполнялось, — а код возврата — от проверок.
    # Счётчики доли — со своим номером: повтор доли заменяет её прежние,
    # а не складывается с ними, и номер процесса другой доли их не затрёт.
    KIND=game; [ "$ENGINE" -eq 1 ] && KIND=engine
    SH="${HOSTCHECK_SHARD:-}"; PREFIX=""
    if [ "$KIND" = engine ] || [ -z "$SH" ] || [ "${SH%%/*}" = 1 ]; then
        rm -rf "$OUT/prof-$KIND"
    else
        rm -f "$OUT/prof-$KIND/s${SH%%/*}-"*.profraw
    fi
    [ "$KIND" = game ] && [ -n "$SH" ] && PREFIX="s${SH%%/*}-"
    mkdir -p "$OUT/prof-$KIND"
    (cd "$PROJ" && LLVM_PROFILE_FILE="$OUT/prof-$KIND/${PREFIX}%p.profraw" "$BIN" "${FILTER[@]}")
    rc=$?
    python3 "$PROJ/tools/hostcheck/coverage.py" "$BIN" "$OUT/prof-$KIND" \
        "$PROJ/build/coverage/$KIND" || exit 1
    exit "$rc"
fi
cd "$PROJ" && "$BIN" "${FILTER[@]}"
