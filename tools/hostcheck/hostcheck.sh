#!/usr/bin/env bash
# ============================================================
# hostcheck.sh — предметная часть hostcheck: компиляция и линковка
# всего нативного кода на обычном Linux-хосте, без Android NDK, и
# проверки движка и игры.
#
# Вход проверок — tools/hostcheck/run.sh, обёртка над DP Verify
# (DECISIONS.md, Р21): общие проверки (структура и корень, секреты,
# растровые картинки, ссылки в документах и на решения, формат) и
# дешёвые проверки проекта (граница движка, уведомления лицензий,
# готовность в README, самопроверки выбора и поиска) гоняет DP Verify,
# а этот скрипт — команда его профиля project.hostcheck
# (tools/dpverify.toml). Сам по себе статику DP Verify он не гоняет.
#
# Назначение: поймать ошибки компиляции и неразрешённые символы
# до того, как код попадёт на устройство. NDK нужен только для
# настоящей сборки APK (gradle); здесь используются
# заголовки-заглушки Android/AAudio из tools/hostcheck/include
# и заглушки символов Vulkan/Android из stubs.c.
#
#   tools/hostcheck/hostcheck.sh            — движок, затем игра: всё ниже
#   tools/hostcheck/hostcheck.sh --engine   — только движок: он собирается
#                                             без игры, линкуется отдельно
#                                             и проходит свои проверки
#   tools/hostcheck/hostcheck.sh --game     — только игра (движок в ней
#                                             компилируется как её часть)
#   tools/hostcheck/hostcheck.sh --syntax   — только компиляция; вместе с
#                                             --engine — только движка
#   tools/hostcheck/hostcheck.sh --deps     — только скачать third_party
#                                             (хук веб-сессии через run.sh)
#   tools/hostcheck/hostcheck.sh --tsan     — проверки движка и игры и
#                                             минута soak под ThreadSanitizer
#                                             (sanitize.sh, build/quick-tsan)
#   tools/hostcheck/hostcheck.sh --coverage — покрытие проверок движка и
#                                             игры (llvm-cov, coverage.py):
#                                             отчёт в build/coverage, без
#                                             порога
#   HOSTCHECK_SHARD=k/n … --tsan | --coverage — доля k из n тестов игры:
#                                             под TSan и счётчиками они идут
#                                             часами, дольше предела команды
#                                             сессии; доли вместе — все группы
#                                             (docs/PROCESS.md, «Когда проверки»)
#   tools/hostcheck/hostcheck.sh --tidy     — clang-tidy с узким набором
#                                             (tidy.sh, clang-tidy.yaml)
#   tools/hostcheck/hostcheck.sh --affected — только то, что задели
#                                             изменения (affected.py);
#                                             неизвестное и случаи из
#                                             «Когда проверки» —
#                                             полный прогон этого скрипта
#   tools/hostcheck/hostcheck.sh --part N   — часть N из 5 полного прогона
#                                             (или HOSTCHECK_PART=N — так
#                                             её передаёт run.sh --ci --part N
#                                             через DP Verify): 1 — сборка,
#                                             статика, движок и полигон,
#                                             тесты; 2–4 — тесты под ASan
#                                             и UBSan долями 1/3, 2/3, 3/3;
#                                             5 — всё после них: soak,
#                                             реки, один мир, пороги,
#                                             Java, кадры Vulkan. Пять
#                                             частей на одном коммите —
#                                             то же, что прогон целиком
#                                             (docs/PROCESS.md, «Полный
#                                             прогон по частям»)
#
# Движок и игра проверяются раздельно (решение Р1): изменение игры —
# --game, изменение движка — ещё и --engine (check_engine_boundary.py
# --changed). Без ключа — оба.
#
# Возвращает 0, только если всё собралось, слинковалось и прошло.
# ============================================================
set -u

PROJ="$(cd "$(dirname "$0")/../.." && pwd)"
CPP_DIR="$PROJ/app/src/main/cpp"
SRC_DIR="$CPP_DIR/src"
TP="$PROJ/third_party"
OUT="$PROJ/build/hostcheck"

# ---- проверка по изменениям ----
# Разбирается до остального: --affected отдаёт выбор проверок
# affected.py, а тот для полного прогона снова зовёт этот скрипт.
AFFECTED=0
ARGS=()
for arg in "$@"; do
    case "$arg" in
        --affected) AFFECTED=1 ;;
        *) ARGS+=("$arg") ;;
    esac
done
if [ "$AFFECTED" -eq 1 ]; then
    exec python3 "$PROJ/tools/hostcheck/affected.py" "${ARGS[@]}"
fi

SYNTAX_ONLY=0
DEPS_ONLY=0
TSAN_ONLY=0
COVERAGE_ONLY=0
TIDY_ONLY=0
MODE=all
# Часть полного прогона: 0 — весь прогон (поручение автора 28 октября
# 2026: команда сессии идёт не дольше 2 ч, а тесты под ASan одни идут
# дольше — полный прогон делится на части, docs/PROCESS.md).
PART="${HOSTCHECK_PART:-0}"
PARTS=5
SAN_SHARDS=3
NEXT_IS_PART=0
for arg in "$@"; do
    if [ "$NEXT_IS_PART" -eq 1 ]; then PART="$arg"; NEXT_IS_PART=0; continue; fi
    case "$arg" in
        --syntax) SYNTAX_ONLY=1 ;;
        --engine) MODE=engine ;;
        --game)   MODE=game ;;
        --deps)   DEPS_ONLY=1 ;;
        --tsan)   TSAN_ONLY=1 ;;
        --coverage) COVERAGE_ONLY=1 ;;
        --tidy)   TIDY_ONLY=1 ;;
        --part)   NEXT_IS_PART=1 ;;
        *) echo "hostcheck: неизвестный ключ $arg (есть --engine, --game, --syntax, --deps, --tsan, --coverage, --tidy, --affected, --part N)"; exit 2 ;;
    esac
done
case "$PART" in
    [0-$PARTS]) ;;
    *) echo "hostcheck: часть «$PART» — нужно число от 1 до $PARTS"; exit 2 ;;
esac
if [ "$PART" -ne 0 ] && { [ "$MODE" != all ] || [ $((SYNTAX_ONLY + DEPS_ONLY + TSAN_ONLY + COVERAGE_ONLY + TIDY_ONLY)) -gt 0 ]; }; then
    echo "hostcheck: --part — часть полного прогона, без других ключей"; exit 2
fi
# inPart N… — шаг идёт в прогоне целиком и в названных частях.
inPart() {
    [ "$PART" -eq 0 ] && return 0
    local p
    for p in "$@"; do [ "$PART" -eq "$p" ] && return 0; done
    return 1
}
[ "$PART" -ne 0 ] && echo "==> Часть $PART из $PARTS полного прогона"

CXX="${CXX:-clang++}"
CC="${CC:-clang}"

command -v "$CXX" >/dev/null 2>&1 || { echo "hostcheck: не найден $CXX"; exit 1; }

# ---- зависимости ----
# Коммитами, со сверкой уже скачанного при каждом запуске: tools/deps.sh.
"$PROJ/tools/deps.sh" glm entt tomlplusplus Vulkan-Headers SDL || {
    echo "hostcheck: зависимости не получены"; exit 1; }
if [ "$DEPS_ONLY" -eq 1 ]; then
    echo "✓ Зависимости на месте: $TP"
    exit 0
fi

# ---- --tsan: проверки под ThreadSanitizer ----
# Отдельным ключом, а не шагом полного прогона: TSan не живёт в одной
# программе с ASan, сборка — своя (build/quick-tsan), а прогон под ним
# в разы медленнее. Ловит гонки данных потоков планировщика задач
# (подгрузка, меширование, генерация, сохранение) — sanitize.sh. С
# --engine — только движок, с --game — тесты игры и soak.
# Доля (HOSTCHECK_SHARD=k/n) — у --tsan и --coverage: движок — в первой
# доле, тесты игры — своя доля групп (tests_main.cpp), soak — в
# последней; без доли — всё сразу.
# Доля, унаследованная из окружения, у других режимов молча сузила бы
# прогон (тесты игры читают её сами) — это отказ, а не тихая часть.
SHARD_K=0; SHARD_N=0
if [ -n "${HOSTCHECK_SHARD:-}" ]; then
    [ $((TSAN_ONLY + COVERAGE_ONLY)) -gt 0 ] ||
        { echo "hostcheck: HOSTCHECK_SHARD — только с --tsan или --coverage (части полного прогона — --part N)"; exit 2; }
    [ "$MODE" != engine ] ||
        { echo "hostcheck: доля — у тестов игры; проверки движка идут в первой доле, без --engine"; exit 2; }
    [[ "$HOSTCHECK_SHARD" =~ ^([1-9][0-9]*)/([1-9][0-9]*)$ ]] &&
        [ "${BASH_REMATCH[1]}" -le "${BASH_REMATCH[2]}" ] ||
        { echo "hostcheck: HOSTCHECK_SHARD=$HOSTCHECK_SHARD — нужно k/n, 1 <= k <= n"; exit 2; }
    SHARD_K="${BASH_REMATCH[1]}"; SHARD_N="${BASH_REMATCH[2]}"
    echo "==> Доля $SHARD_K из $SHARD_N тестов игры"
fi
firstShard() { [ "$SHARD_N" -eq 0 ] || [ "$SHARD_K" -eq 1 ]; }
lastShard()  { [ "$SHARD_N" -eq 0 ] || [ "$SHARD_K" -eq "$SHARD_N" ]; }
# Тесты доли k из n (журнал $1) назвали её и что-то проверили — иначе
# шли целиком или вхолостую: «0 из 0» — тоже зелёный итог, и доля, в
# которую не попала ни одна группа, молча ничего бы не проверила.
# Без доли (n = 0) — ничего.
shardRan() {
    local log="$1" k="$2" n="$3"
    [ "$n" -eq 0 ] && return 0
    grep -q "доля $k из $n" "$log" ||
        { echo "✗ Тесты не назвали свою долю — шли целиком или не шли"; return 1; }
    grep -qE 'итог: [1-9][0-9]* из' "$log" ||
        { echo "✗ В долю $k не попало ни одной проверки"; return 1; }
}

if [ "$TSAN_ONLY" -eq 1 ]; then
    mkdir -p "$OUT"
    . "$PROJ/tools/hostcheck/sanitize.sh"
    tsanFail() {
        grep -m1 -E "ThreadSanitizer: |    FAIL |ПЛОХО|✗" "$1" | sed 's/^/    /'
        tail -40 "$1" | sed 's/^/    /'
        echo "    журнал: $1"
        exit 1
    }
    echo "==> Проба ThreadSanitizer..."
    tsan_probe "$OUT" || exit 1
    echo "✓ гонку двух потоков TSan ловит и останавливает"
    if [ "$MODE" != game ] && firstShard; then
        echo "==> Проверки движка под TSan..."
        "$PROJ/tools/hostcheck/quick.sh" --tsan --engine > "$OUT/tsan-engine.log" 2>&1 ||
            { echo "✗ Проверки движка под TSan:"; tsanFail "$OUT/tsan-engine.log"; }
        echo "✓ Под TSan: $(grep -E 'итог:' "$OUT/tsan-engine.log" | tail -1 | sed 's/^ *итог: //')"
    fi
    if [ "$MODE" != engine ]; then
        echo "==> Тесты под TSan..."
        "$PROJ/tools/hostcheck/quick.sh" --tsan > "$OUT/tsan-game.log" 2>&1 ||
            { echo "✗ Тесты под TSan:"; tsanFail "$OUT/tsan-game.log"; }
        shardRan "$OUT/tsan-game.log" "$SHARD_K" "$SHARD_N" || exit 1
        echo "✓ Под TSan: $(grep -E 'итог:' "$OUT/tsan-game.log" | tail -1 | sed 's/^ *итог: //')"
    fi
    if [ "$MODE" != engine ] && ! lastShard; then
        echo "✓ ThreadSanitizer, доля $SHARD_K из $SHARD_N: гонок не найдено (soak — в последней доле)"
        exit 0
    fi
    if [ "$MODE" != engine ]; then
        # Минута настоящей сессии — самая многопоточная проверка: подгрузка
        # и меширование на планировщике, правки блоков, сохранение.
        echo "==> Короткий soak под TSan..."
        if ! "$CXX" -std=c++20 -O1 "${TSAN_FLAGS[@]}" \
                -D__ANDROID__ -DVK_USE_PLATFORM_ANDROID_KHR \
                -DGLM_FORCE_DEPTH_ZERO_TO_ONE -DGLM_ENABLE_EXPERIMENTAL -DENTT_NO_ETO -DHOSTCHECK=1 \
                -I "$SRC_DIR" -I "$PROJ/tools/hostcheck/include" \
                -isystem "$TP/glm" -isystem "$TP/entt/include" -isystem "$TP/tomlplusplus/include" -isystem "$TP/Vulkan-Headers/include" \
                -o "$PROJ/build/quick-tsan/soak" "$PROJ/tools/soak/soak.cpp" "$PROJ"/build/quick-tsan/obj/*.o \
                -lz -lpthread -ldl 2> "$OUT/tsan-soak-build.err"; then
            echo "✗ soak не собрался под TSan:"
            head -20 "$OUT/tsan-soak-build.err" | sed 's/^/    /'
            exit 1
        fi
        mkdir -p "$PROJ/build/soak"
        (cd "$PROJ" && build/quick-tsan/soak --minutes 1 --quiet) > "$OUT/tsan-soak.log" 2>&1 ||
            { echo "✗ soak под TSan:"; tsanFail "$OUT/tsan-soak.log"; }
        echo "✓ soak под TSan: минута сессии, гонок нет"
    fi
    echo "✓ ThreadSanitizer: гонок не найдено"
    exit 0
fi

# ---- --tidy: clang-tidy с узким набором ----
# Отдельным ключом: около 15 минут на четырёх ядрах (tidy.sh). Набор и
# исключения с причинами — clang-tidy.yaml; находка — провал.
if [ "$TIDY_ONLY" -eq 1 ]; then
    echo "==> clang-tidy (bugprone-*, performance-*)..."
    exec "$PROJ/tools/hostcheck/tidy.sh"
fi

# ---- --coverage: покрытие проверок ----
# Отдельным ключом, без порога (docs/audits/TESTING_AUDIT.md, §3, п. 3):
# сборка своя (build/quick-cov), прогон под счётчиками медленнее, а итог —
# список слепых зон, а не «зелёный/красный». Красный — только если
# проверки упали или отчёт не собрался. С --engine — только движок, с
# --game — только игра.
if [ "$COVERAGE_ONLY" -eq 1 ]; then
    mkdir -p "$OUT"
    covFail() {
        grep -m1 -E "    FAIL |ПЛОХО|✗" "$1" | sed 's/^/    /'
        tail -30 "$1" | sed 's/^/    /'
        echo "    журнал: $1"
        exit 1
    }
    for kind in engine game; do
        [ "$MODE" = all ] || [ "$MODE" = "$kind" ] || continue
        [ "$kind" = engine ] && ! firstShard && continue
        key=(); [ "$kind" = engine ] && key=(--engine)
        echo "==> Покрытие: проверки $( [ "$kind" = engine ] && echo движка || echo игры )..."
        "$PROJ/tools/hostcheck/quick.sh" --coverage "${key[@]}" > "$OUT/coverage-$kind.log" 2>&1 ||
            { echo "✗ Покрытие ($kind):"; covFail "$OUT/coverage-$kind.log"; }
        [ "$kind" = game ] && { shardRan "$OUT/coverage-$kind.log" "$SHARD_K" "$SHARD_N" || exit 1; }
        sed -n '/^подсистема/,$p' "$OUT/coverage-$kind.log"
    done
    exit 0
fi

# ---- список исходников: диск против CMake ----
# Движок — cmake/engine_sources.cmake, игра — цель native-lib в
# CMakeLists.txt. Платформа компьютера (src/platform/sdl) в APK не
# входит — её проверяет свой шаг ниже, уже без Android.
mapfile -t DISK < <(cd "$CPP_DIR" && find src -name '*.cpp' -not -path 'src/platform/sdl/*' | sort)
mapfile -t ENGINE_LIST < <(sed 's/#.*//' "$CPP_DIR/cmake/engine_sources.cmake" \
    | grep -oE 'src/[A-Za-z0-9_/.-]+\.cpp' | grep -v '^src/platform/sdl/' | sort)
mapfile -t CMAKE_LIST < <( { printf '%s\n' "${ENGINE_LIST[@]}"
    sed -n '/add_library(native-lib SHARED/,/^)/p' "$CPP_DIR/CMakeLists.txt" \
        | grep -oE 'src/[A-Za-z0-9_/.-]+\.cpp'; } | sort)

MISSING=$(comm -13 <(printf '%s\n' "${DISK[@]}") <(printf '%s\n' "${CMAKE_LIST[@]}"))
ORPHAN=$(comm -23 <(printf '%s\n' "${DISK[@]}") <(printf '%s\n' "${CMAKE_LIST[@]}"))
FAIL=0
if [ -n "$MISSING" ]; then
    echo "✗ В списках CMake перечислены отсутствующие файлы:"; echo "$MISSING" | sed 's/^/    /'
    FAIL=1
fi
if [ -n "$ORPHAN" ]; then
    echo "✗ Файлы на диске не перечислены ни в CMakeLists.txt, ни в cmake/engine_sources.cmake:"
    echo "$ORPHAN" | sed 's/^/    /'
    FAIL=1
fi
[ "$FAIL" -eq 1 ] && exit 1
mapfile -t GAME_LIST < <(comm -23 <(printf '%s\n' "${DISK[@]}") <(printf '%s\n' "${ENGINE_LIST[@]}"))

# Граница движка, уведомления сторонних лицензий, секреты, растровые
# картинки, готовность в README, самопроверки выбора проверок и поиска
# по коду — до компиляции и в любом режиме — гоняет DP Verify
# (run.sh → tools/dpv/dpv, DECISIONS.md, Р21).

# ---- компиляция ----
rm -rf "$OUT"; mkdir -p "$OUT/obj"
FLAGS=(
    -std=c++20 -fsyntax-only
    -D__ANDROID__ -DVK_USE_PLATFORM_ANDROID_KHR -DGLM_FORCE_DEPTH_ZERO_TO_ONE
    -DGLM_ENABLE_EXPERIMENTAL -DENTT_NO_ETO -DHOSTCHECK=1
    -I "$SRC_DIR" -I "$PROJ/tools/hostcheck/include"
    -isystem "$TP/glm" -isystem "$TP/entt/include" -isystem "$TP/tomlplusplus/include" -isystem "$TP/Vulkan-Headers/include"
    -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers
    # Как в настоящей сборке: без исключений и RTTI. Иначе хост
    # принимает try/throw, dynamic_cast и typeid, а устройство — нет.
    -fno-exceptions -fno-rtti
)
COMPILE_FLAGS=("${FLAGS[@]}")
if [ "$SYNTAX_ONLY" -eq 0 ]; then
    COMPILE_FLAGS=("${FLAGS[@]/-fsyntax-only/-c}")
    COMPILE_FLAGS+=(-fPIC -O1 -g0)
fi

NPROC="$(nproc 2>/dev/null || echo 4)"
LOG="$OUT/compile.log"; : > "$LOG"

obj_of() { echo "$OUT/obj/$(echo "${1%.cpp}" | tr '/' '_').o"; }

# compile_files ЧТО ФАЙЛ… — компиляция в $OUT/obj. Ошибка или
# предупреждение завершают проверку.
compile_files() {
    local what="$1"; shift
    local files=("$@") running=0 f err part="$OUT/compile-part.log"
    rm -f "$OUT/failed.txt"
    echo "==> Компиляция: $what, ${#files[@]} файлов (-j$NPROC)..."
    for f in "${files[@]}"; do
        (
            args=("${COMPILE_FLAGS[@]}")
            [ "$SYNTAX_ONLY" -eq 0 ] && args+=(-o "$(obj_of "$f")")
            "$CXX" "${args[@]}" "$CPP_DIR/$f" 2> "$OUT/$(echo "$f" | tr '/' '_').err" \
                || echo "$f" >> "$OUT/failed.txt"
        ) &
        running=$((running+1))
        if [ "$running" -ge "$NPROC" ]; then wait -n 2>/dev/null || wait; running=$((running-1)); fi
    done
    wait

    : > "$part"
    for f in "${files[@]}"; do
        err="$OUT/$(echo "$f" | tr '/' '_').err"
        [ -s "$err" ] && { echo "########## $f"; cat "$err"; } >> "$part"
    done
    cat "$part" >> "$LOG"

    # grep -c печатает «0» и выходит с кодом 1, когда совпадений нет.
    # Связка «|| echo 0» дописывала к этому нулю ещё один, счётчик
    # становился двухстрочным, и сравнение ниже падало с «integer
    # expression expected» — то есть проверка предупреждений молча не
    # работала. «|| true» оставляет ровно то, что напечатал grep.
    local errors warns
    errors=$( { grep -c "error:" "$part" || true; } 2>/dev/null )
    warns=$( { grep -c "warning:" "$part" || true; } 2>/dev/null )
    if [ -s "$OUT/failed.txt" ]; then
        echo "✗ Не скомпилировалось файлов: $(sort -u "$OUT/failed.txt" | wc -l) из ${#files[@]}, ошибок: $errors"
        grep "error:" "$part" | head -40
        echo "    полный лог: $LOG"
        exit 1
    fi
    echo "✓ Скомпилировано ${#files[@]}/${#files[@]}, ошибок: 0, предупреждений: $warns"
    # Держим ноль намеренно: каждое предупреждение здесь оказалось либо
    # мёртвым кодом, либо забытой строкой, и разбирать их поштучно проще,
    # пока их ноль, чем когда накопилось два десятка. Отключается на
    # случай другой версии компилятора: HOSTCHECK_WARN_FATAL=0.
    if [ "$warns" -gt 0 ]; then
        echo "    предупреждения: $LOG"
        grep -E "warning:" "$part" | sed 's|^|    |' | head -20
        if [ "${HOSTCHECK_WARN_FATAL:-1}" -eq 1 ]; then
            echo "✗ Предупреждения считаются ошибкой (HOSTCHECK_WARN_FATAL=0 чтобы снять)"
            exit 1
        fi
    fi
}

# ---- санитайзеры: помощники шагов «… под ASan и UBSan» ----
# Сборка и прогон — quick.sh --sanitize (свои объекты в build/quick-san,
# флаги — sanitize.sh). Нет рантайма или санитайзер не ловит нарочную
# ошибку пробы — провал, а не пропуск: проверка, которая молча не шла,
# хуже, чем никакой. quick.sh --sanitize ещё сверяет, что каждый объект
# инструментирован (sanitize.sh).
sanitizerReady() {
    . "$PROJ/tools/hostcheck/sanitize.sh"
    sanitizer_probe "$OUT"
}
# Первая находка санитайзера или проваленная проверка — и хвост журнала.
sanitizerFail() {
    grep -m1 -E "runtime error|ERROR: [A-Za-z]+Sanitizer|SUMMARY: |    FAIL |ПЛОХО|✗" "$1" | sed 's/^/    /'
    tail -25 "$1" | sed 's/^/    /'
    echo "    журнал: $1"
    exit 1
}

# ---- части 2–4: тесты игры под ASan и UBSan, долями ----
# Те же проверки, что шаг «Тесты под ASan и UBSan» прогона целиком, —
# каждая n-я группа (tests_main.cpp, HOSTCHECK_SHARD): доли вместе —
# ровно все группы. Сборка — своя, quick.sh --sanitize; остальное
# прогона этим частям не нужно.
if [ "$PART" -ge 2 ] && [ "$PART" -le $((SAN_SHARDS + 1)) ]; then
    SHARD=$((PART - 1))
    echo "==> Тесты под ASan и UBSan, доля $SHARD из $SAN_SHARDS..."
    sanitizerReady || exit 1
    HOSTCHECK_SHARD="$SHARD/$SAN_SHARDS" "$PROJ/tools/hostcheck/quick.sh" --sanitize \
        > "$OUT/san-game-$SHARD.log" 2>&1 ||
        { echo "✗ Тесты под санитайзерами, доля $SHARD:"; sanitizerFail "$OUT/san-game-$SHARD.log"; }
    shardRan "$OUT/san-game-$SHARD.log" "$SHARD" "$SAN_SHARDS" || exit 1
    echo "✓ Под ASan и UBSan, доля $SHARD из $SAN_SHARDS: $(grep -E 'итог:' "$OUT/san-game-$SHARD.log" | tail -1 | sed 's/^ *итог: //')"
    exit 0
fi

# Заглушки символов Vulkan и Android — и движку, и игре.
if [ "$SYNTAX_ONLY" -eq 0 ]; then
    "$CC" -c -fPIC -O0 -o "$OUT/obj/_stubs.o" "$PROJ/tools/hostcheck/stubs.c" \
         -I "$PROJ/tools/hostcheck/include" -isystem "$TP/Vulkan-Headers/include" \
         -DVK_USE_PLATFORM_ANDROID_KHR 2> "$OUT/stubs.err" || {
            echo "✗ Не скомпилировались заглушки"; cat "$OUT/stubs.err"; exit 1; }
fi

# ============================================================
# Движок (решение Р1): собирается, линкуется и проверяется без игры.
# В части 5 его проверки уже прошли (часть 1): движок там собирается
# вместе с игрой, как у --game.
# ============================================================
if [ "$MODE" != game ] && inPart 1; then
    compile_files "движок" "${ENGINE_LIST[@]}"

    # Платформа компьютера — тоже движок: без __ANDROID__, без
    # заглушек NDK и с заголовками SDL. Полная сборка и запуск —
    # tools/desktop/run.sh.
    echo "==> Движок: платформа компьютера (SDL3)..."
    if ! "$CXX" -std=c++20 -fsyntax-only -Werror \
            -DGLM_FORCE_DEPTH_ZERO_TO_ONE -DGLM_ENABLE_EXPERIMENTAL -DENTT_NO_ETO \
            -I "$SRC_DIR" -isystem "$TP/glm" -isystem "$TP/entt/include" \
            -isystem "$TP/Vulkan-Headers/include" -isystem "$TP/SDL/include" \
            -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
            -fno-exceptions -fno-rtti "$CPP_DIR/src/platform/sdl/sdl_platform.cpp" \
            2> "$OUT/desktop-engine.err"; then
        echo "✗ платформа SDL3 не собирается:"
        head -20 "$OUT/desktop-engine.err" | sed 's/^/    /'
        exit 1
    fi
    echo "✓ платформа SDL3 компилируется"

    if [ "$SYNTAX_ONLY" -eq 0 ]; then
        ENGINE_OBJS=()
        for f in "${ENGINE_LIST[@]}"; do ENGINE_OBJS+=("$(obj_of "$f")"); done

        # Движок — отдельной библиотекой, без единого объекта игры.
        # Граница выше смотрит на #include; здесь — на символы: вызов
        # игры через объявление без включения тоже не пройдёт.
        echo "==> Движок: линковка без игры..."
        if ! "$CXX" -shared -o "$OUT/libvoxel_engine.so" "${ENGINE_OBJS[@]}" "$OUT/obj/_stubs.o" \
                -lz -lpthread -ldl -Wl,--no-undefined 2> "$OUT/link-engine.err"; then
            echo "✗ Движок не линкуется без игры:"
            grep -E "undefined|error" "$OUT/link-engine.err" | sed 's/^/    /' | head -40
            echo "    полный лог: $OUT/link-engine.err"
            exit 1
        fi
        echo "✓ Движок слинкован без игры: $OUT/libvoxel_engine.so ($(du -h "$OUT/libvoxel_engine.so" | cut -f1)), неразрешённых символов нет"

        # Проверки движка — только с объектами движка: включить игру
        # им не даёт граница, слинковаться с ней — этот список.
        echo "==> Проверки движка..."
        if ! "$CXX" -std=c++20 -O1 -g0 \
                -D__ANDROID__ -DVK_USE_PLATFORM_ANDROID_KHR \
                -DGLM_FORCE_DEPTH_ZERO_TO_ONE -DGLM_ENABLE_EXPERIMENTAL -DENTT_NO_ETO -DHOSTCHECK=1 \
                -I "$SRC_DIR" -I "$PROJ/tools/hostcheck/include" \
                -isystem "$TP/glm" -isystem "$TP/entt/include" -isystem "$TP/Vulkan-Headers/include" \
                -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
                -fno-exceptions -fno-rtti \
                -o "$OUT/engine_tests" "$PROJ/tools/hostcheck/engine_tests.cpp" \
                "${ENGINE_OBJS[@]}" "$OUT/obj/_stubs.o" -lz -lpthread -ldl \
                2> "$OUT/engine-tests-build.err"; then
            echo "✗ Проверки движка не собрались:"
            head -30 "$OUT/engine-tests-build.err" | sed 's/^/    /'
            exit 1
        fi
        if ! "$OUT/engine_tests"; then
            echo "✗ Проверки движка не прошли"
            exit 1
        fi

        # Те же проверки под AddressSanitizer и UndefinedBehaviorSanitizer.
        # Первый прогон в сессии собирает объекты (build/quick-san), дальше
        # — только изменённое; найденное — провал (sanitize.sh).
        echo "==> Проверки движка под ASan и UBSan..."
        sanitizerReady || exit 1
        "$PROJ/tools/hostcheck/quick.sh" --sanitize --engine > "$OUT/san-engine.log" 2>&1 ||
            { echo "✗ Проверки движка под санитайзерами:"; sanitizerFail "$OUT/san-engine.log"; }
        echo "✓ Под ASan и UBSan: $(grep -E 'итог:' "$OUT/san-engine.log" | tail -1 | sed 's/^ *итог: //')"

        # ---- Полигон движка (решение Р5) ----
        #
        # Второй потребитель движка: программа из объектов движка и
        # своих файлов, без единого объекта игры. Здесь — логика
        # автоматического режима без поверхности: миры, участники,
        # правки и сохранение, звук, галерея. Кадры — ниже, настоящим
        # Vulkan, если он есть.
        echo "==> Полигон движка: сборка без игры и логика..."
        mkdir -p "$OUT/polygon-obj"
        POLY_OBJS=()
        for f in "$PROJ"/polygon/src/*.cpp; do
            o="$OUT/polygon-obj/$(basename "${f%.cpp}").o"
            POLY_OBJS+=("$o")
            if ! "$CXX" "${COMPILE_FLAGS[@]}" -DVOXEL_NO_SDL -Werror -o "$o" "$f" \
                    2> "$OUT/polygon-build.err"; then
                echo "✗ полигон не компилируется: $f"
                head -30 "$OUT/polygon-build.err" | sed 's/^/    /'
                exit 1
            fi
        done
        if ! "$CXX" -o "$OUT/polygon" "${POLY_OBJS[@]}" "${ENGINE_OBJS[@]}" "$OUT/obj/_stubs.o" \
                -lz -lpthread -ldl 2> "$OUT/polygon-link.err"; then
            echo "✗ Полигон не линкуется с одним движком:"
            grep -E "undefined|error" "$OUT/polygon-link.err" | sed 's/^/    /' | head -30
            exit 1
        fi
        if ! "$OUT/polygon" --auto --no-gpu --assets "$PROJ/polygon/data" \
                --data "$OUT/polygon-data" > "$OUT/polygon.log" 2>&1; then
            echo "✗ Полигон без поверхности:"
            grep -E "FAIL|^полигон:" "$OUT/polygon.log" | head -20 | sed 's/^/    /'
            echo "    полный лог: $OUT/polygon.log"
            exit 1
        fi
        echo "✓ $(grep -E '^полигон: [0-9]' "$OUT/polygon.log")"
        # Путь телефона: касания, и после проверок полигон не
        # закрывается, а отдаётся человеку — проверяется, что ему
        # досталось (кнопки, раскладка, итог, замер по кнопке). Без
        # этого прогона телефон и хост расходятся ровно там, где хост
        # уже вышел.
        rm -rf "$OUT/polygon-data"
        if ! "$OUT/polygon" --auto --no-gpu --phone --assets "$PROJ/polygon/data" \
                --data "$OUT/polygon-data" > "$OUT/polygon-phone.log" 2>&1; then
            echo "✗ Полигон по пути телефона:"
            grep -E "FAIL|^полигон:" "$OUT/polygon-phone.log" | head -20 | sed 's/^/    /'
            echo "    полный лог: $OUT/polygon-phone.log"
            exit 1
        fi
        echo "✓ путь телефона: $(grep -E '^полигон: [0-9]' "$OUT/polygon-phone.log")"
        # Окно полигона — платформа SDL3, как у Galdhold на компьютере.
        if ! "$CXX" -std=c++20 -fsyntax-only -Werror \
                -DGLM_FORCE_DEPTH_ZERO_TO_ONE -DGLM_ENABLE_EXPERIMENTAL -DENTT_NO_ETO \
                -I "$SRC_DIR" -isystem "$TP/glm" -isystem "$TP/entt/include" \
                -isystem "$TP/Vulkan-Headers/include" -isystem "$TP/SDL/include" \
                -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
                -fno-exceptions -fno-rtti "$PROJ/polygon/src/main.cpp" 2> "$OUT/polygon-sdl.err"; then
            echo "✗ интерактивный режим полигона (SDL3) не компилируется:"
            head -20 "$OUT/polygon-sdl.err" | sed 's/^/    /'
            exit 1
        fi

        # ---- Полигон: кадры на поверхности без экрана ----
        #
        # Сборка — своей CMake (polygon/CMakeLists.txt): только список
        # движка и polygon/src. Кадры на lavapipe со слоем проверки:
        # три тестовых мира, три уровня графики, тела и интерфейс — по
        # пути телефона (--phone), раскладка сверяется с окном; показанный
        # кадр — числами: закрашен ли весь, нет ли шва у края, та же ли
        # картинка при другом разрешении и сглаживании.
        . "$PROJ/tools/glsl-cc.sh"
        if { [ -f /usr/share/vulkan/icd.d/lvp_icd.json ] || [ -n "${VK_ICD_FILENAMES:-}" ]; } &&
                command -v cmake >/dev/null 2>&1 && glsl_find; then
            echo "==> Полигон: кадры настоящим Vulkan со слоем проверки..."
            mkdir -p "$OUT/shaders"
            for f in "$CPP_DIR"/shaders/*.vert "$CPP_DIR"/shaders/*.frag \
                     "$PROJ"/polygon/shaders/*.vert "$PROJ"/polygon/shaders/*.frag; do
                glsl_compile "$f" "$OUT/shaders/$(basename "$f").spv" >/dev/null 2>> "$OUT/polygon-shaders.err" || {
                    echo "✗ шейдер не скомпилировался: $f"; tail -5 "$OUT/polygon-shaders.err"; exit 1; }
            done
            POLY_BUILD="$PROJ/build/polygon/headless"
            GEN=""
            command -v ninja >/dev/null 2>&1 && GEN="-G Ninja"
            if ! { cmake -S "$PROJ/polygon" -B "$POLY_BUILD" $GEN \
                       -DPOLYGON_SDL=OFF -DCMAKE_BUILD_TYPE= \
                       -DCMAKE_CXX_COMPILER="$CXX" -DCMAKE_C_COMPILER="$CC" \
                       -DCMAKE_CXX_FLAGS="-O1 -g0" >/dev/null &&
                   cmake --build "$POLY_BUILD" --parallel "$NPROC"; } > "$OUT/polygon-cmake.log" 2>&1; then
                echo "✗ Полигон не собрался своей сборкой:"
                grep -E "error|undefined" "$OUT/polygon-cmake.log" | head -20 | sed 's/^/    /'
                exit 1
            fi
            rm -rf "$OUT/polygon-data"
            if ! VK_ICD_FILENAMES="${VK_ICD_FILENAMES:-/usr/share/vulkan/icd.d/lvp_icd.json}" \
                    "$POLY_BUILD/polygon" --auto --phone --assets "$OUT" --assets "$PROJ/polygon/data" \
                    --data "$OUT/polygon-data" > "$OUT/polygon-gpu.log" 2>&1; then
                echo "✗ Полигон с кадрами:"
                grep -E "FAIL|^полигон:" "$OUT/polygon-gpu.log" | head -20 | sed 's/^/    /'
                echo "    полный лог: $OUT/polygon-gpu.log"
                exit 1
            fi
            LAYER=""
            [ -f /usr/share/vulkan/explicit_layer.d/VkLayer_khronos_validation.json ] ||
                LAYER=" (слоя проверки нет: apt-get install -y vulkan-validationlayers)"
            echo "✓ $(grep -E '^полигон: [0-9]' "$OUT/polygon-gpu.log")$LAYER"
            # Своя сборка полигона (CMake, как APK) подписывает журнал
            # коммитом: без него таблицу замера с телефона не привязать
            # к коду.
            if ! grep -q "полигон: сборка " "$OUT/polygon-gpu.log" ||
                    grep -q "полигон: сборка неизвестна" "$OUT/polygon-gpu.log"; then
                echo "✗ Полигон своей сборкой не пишет в журнал отпечаток коммита"
                exit 1
            fi
        else
            echo "==> Полигон: кадры пропущены (нужны lavapipe, cmake и компилятор шейдеров;"
            echo "    apt-get install -y mesa-vulkan-drivers vulkan-validationlayers glslang-tools cmake)"
        fi
    fi
fi

if [ "$MODE" = engine ]; then
    [ "$SYNTAX_ONLY" -eq 0 ] && echo "✓ Движок проверен отдельно от игры"
    exit 0
fi

# ============================================================
# Galdhold: игра поверх движка.
# ============================================================
if [ "$MODE" = game ] || [ "$PART" -eq $PARTS ]; then
    compile_files "игра с движком" "${DISK[@]}"
else
    compile_files "игра" "${GAME_LIST[@]}"
fi

[ "$SYNTAX_ONLY" -eq 1 ] && exit 0

# ---- линковка ----
echo "==> Линковка..."
if ! "$CXX" -shared -o "$OUT/libnative-lib.so" "$OUT"/obj/*.o -lz -lpthread -ldl \
        -Wl,--no-undefined 2> "$OUT/link.err"; then
    echo "✗ Линковка не прошла:"
    grep -E "undefined|error" "$OUT/link.err" | sed 's/^/    /' | head -40
    echo "    полный лог: $OUT/link.err"
    exit 1
fi

SIZE=$(du -h "$OUT/libnative-lib.so" | cut -f1)
echo "✓ Слинковано: $OUT/libnative-lib.so ($SIZE), неразрешённых символов нет"

# ---- шейдеры ----
# Ошибка в GLSL не видна ни компилятору C++, ни тестам логики:
# она всплыла бы только на устройстве чёрным экраном.
. "$PROJ/tools/glsl-cc.sh"
if glsl_find; then
    echo "==> Компиляция шейдеров ($GLSL_CC)..."
    mkdir -p "$OUT/shaders"
    SH_FAIL=0
    for f in "$CPP_DIR"/shaders/*.vert "$CPP_DIR"/shaders/*.frag; do
        [ -f "$f" ] || continue
        # Только stderr: glslangValidator печатает имя файла в stdout
        # и при успехе тоже, а здесь всякая строка считается дефектом.
        if ! glsl_compile "$f" "$OUT/shaders/$(basename "$f").spv" \
                >/dev/null 2>> "$OUT/shaders.err"; then
            SH_FAIL=1
        fi
    done
    if [ "$SH_FAIL" -ne 0 ]; then
        echo "✗ Шейдеры не скомпилировались:"
        sed 's/^/    /' "$OUT/shaders.err" | head -30
        exit 1
    fi
    # Предупреждения тоже считаем дефектом: раньше они молча падали
    # в лог, и warning про precision нашёлся только на устройстве.
    if [ -s "$OUT/shaders.err" ]; then
        echo "✗ Шейдеры собрались с предупреждениями:"
        sed 's/^/    /' "$OUT/shaders.err" | head -30
        exit 1
    fi
    echo "✓ Шейдеров скомпилировано: $(ls "$OUT/shaders" | wc -l), предупреждений нет"
else
    echo "! шейдеры не проверены:"
    glsl_hint | sed 's/^/  /'
fi

# ---- сверка вершинных форматов ----
# Проверяет, что таблицы vk::VertexAttr в C++ совпадают с входами
# шейдеров. Расхождение здесь компилятор не поймает.
echo "==> Вершинные форматы..."
if ! python3 "$PROJ/tools/hostcheck/check_shaders.py"; then
    echo "✗ Вершинные форматы расходятся с шейдерами"
    exit 1
fi

# ---- включай то, что используешь ----
# Транзитивные включения стандартной библиотеки различаются между её
# версиями: std::clamp без <algorithm> собирался здесь и валил CI.
echo "==> Недостающие #include..."
if ! python3 "$PROJ/tools/hostcheck/check_includes.py"; then
    exit 1
fi

# ---- дескрипторы у конвейеров ----
echo "==> Дескрипторы конвейеров..."
if ! python3 "$PROJ/tools/hostcheck/check_bindings.py"; then
    exit 1
fi

# ---- таблицы строк ----
# static_assert ловит забытую строку, но не строку, вставленную не на
# своё место: количество сходится, а все подписи ниже — чужие.
echo "==> Таблицы строк..."
if ! python3 "$PROJ/tools/hostcheck/check_localization.py"; then
    exit 1
fi

# ---- обход граней ----
# Половина каждого куба мобов и NPC просвечивала насквозь: три грани из
# шести были намотаны наоборот. Компилятору такая таблица безразлична.
# ---- компьютер (SDL3) ----
#
# Та же игра без Android: точка входа main() собирается без
# __ANDROID__, без заглушек NDK и с заголовками SDL (платформу SDL3
# проверил шаг движка). Полная сборка и запуск — tools/desktop/run.sh;
# здесь — что код компьютерной ветки вообще компилируется, без
# предупреждений.
echo "==> Компьютер (SDL3): точка входа..."
if ! "$CXX" -std=c++20 -fsyntax-only -Werror \
        -DGLM_FORCE_DEPTH_ZERO_TO_ONE -DGLM_ENABLE_EXPERIMENTAL -DENTT_NO_ETO \
        -I "$SRC_DIR" -isystem "$TP/glm" -isystem "$TP/entt/include" \
        -isystem "$TP/Vulkan-Headers/include" -isystem "$TP/SDL/include" \
        -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
        -fno-exceptions -fno-rtti "$CPP_DIR/src/main.cpp" 2> "$OUT/desktop.err"; then
    echo "✗ src/main.cpp не собирается для компьютера:"
    head -20 "$OUT/desktop.err" | sed 's/^/    /'
    exit 1
fi
echo "✓ main() для компьютера компилируется"

echo "==> Обход граней..."
if ! python3 "$PROJ/tools/hostcheck/check_winding.py"; then
    exit 1
fi

# ---- уровни Android API ----
# Хост компилирует с заглушками, атрибутов доступности из настоящих
# заголовков NDK здесь нет. Без этой проверки «появился в API 26» и
# «убран из NDK r27» выясняются только на устройстве.
echo "==> Уровни Android API..."
if ! python3 "$PROJ/tools/hostcheck/check_android_api.py"; then
    exit 1
fi

# ---- версия игры ----
# ГГГГ.ММ.ДД.N по коммиту (CLAUDE.md, «Версия игры»): APK считает её в
# gradle, игра и программа Windows — в CMake. Одно правило в двух местах
# сверяется здесь, чтобы APK и главный экран не назвали разные версии.
echo "==> Версия игры..."
if ! python3 "$PROJ/tools/hostcheck/check_version.py"; then
    exit 1
fi

# ---- один мир на всех платформах ----
# Мир по одному зерну одинаков бит в бит на телефоне, Windows и Linux
# (DECISIONS Р2): генератор не зовёт libm платформы и собирается со
# строгой плавающей точкой. Сам мир между платформами сравнивает
# tools/worldhash.
echo "==> Один мир: генератор без libm и fast-math..."
if ! python3 "$PROJ/tools/hostcheck/check_det_fp.py"; then
    exit 1
fi

# ---- мёртвый код ----
# Система, написанная целиком и не вызванная никем, — болезнь, которую
# здесь находили не раз: ассортимент торговца, уведомления квестов,
# звуки боя. Объявление без единого вызова — ни из игры, ни из
# проверок и инструментов — роняет сборку: удалить или подключить.
echo "==> Мёртвый код..."
if ! python3 "$PROJ/tools/hostcheck/find_unused.py" --strict; then
    exit 1
fi

# ---- тесты логики ----
#
# Линкуемся с теми же объектными файлами, которые уже собраны выше для
# libnative-lib. Раньше здесь жил список исходников, который
# приходилось дополнять вручную каждый раз, когда проверка задевала
# новую часть игры: связи тянутся далеко (диалог -> квесты ->
# прогрессия -> предметы), и список дорос до четырёх десятков строк,
# а его пополнение выглядело как ошибка линковки, а не как задача.
#
# Конфликта точек входа нет: игра начинается с android_main, а main
# есть только в самих тестах.
echo "==> Тесты..."
# Проверки — по системам (tests_<система>.cpp), порядок запуска —
# tests_main.cpp, общее — tests_common.h. Части собираются
# параллельно, как исходники выше, и линкуются вместе.
TEST_OBJ="$OUT/tests-obj"
rm -rf "$TEST_OBJ" && mkdir -p "$TEST_OBJ"
running=0
for f in "$PROJ"/tools/hostcheck/tests_*.cpp; do
    (
        n="$(basename "${f%.cpp}")"
        "$CXX" -std=c++20 -O1 -g0 -c \
            -D__ANDROID__ -DVK_USE_PLATFORM_ANDROID_KHR \
            -DGLM_FORCE_DEPTH_ZERO_TO_ONE -DGLM_ENABLE_EXPERIMENTAL -DENTT_NO_ETO -DHOSTCHECK=1 \
            -I "$SRC_DIR" -I "$PROJ/tools/hostcheck/include" \
            -isystem "$TP/glm" -isystem "$TP/entt/include" -isystem "$TP/tomlplusplus/include" -isystem "$TP/Vulkan-Headers/include" \
            -o "$TEST_OBJ/$n.o" "$f" 2> "$TEST_OBJ/$n.err" || echo "$n" >> "$TEST_OBJ/failed.txt"
    ) &
    running=$((running+1))
    if [ "$running" -ge "$NPROC" ]; then wait -n 2>/dev/null || wait; running=$((running-1)); fi
done
wait
if [ -s "$TEST_OBJ/failed.txt" ] ||
   ! "$CXX" -o "$OUT/tests" "$TEST_OBJ"/*.o "$OUT"/obj/*.o -lz -lpthread -ldl \
        2> "$TEST_OBJ/link.err"; then
    echo "✗ Тесты не собрались:"
    cat "$TEST_OBJ"/*.err | head -30 | sed 's/^/    /'
    exit 1
fi

if inPart 1 && ! "$OUT/tests"; then
    echo "✗ Тесты не прошли"
    exit 1
fi
if [ "$PART" -eq 1 ]; then
    echo "✓ Часть 1 из $PARTS: сборка, статика, движок, полигон и тесты"
    exit 0
fi

# ---- те же проверки и короткий soak под ASan и UBSan ----
# Ошибка памяти на хосте часто «работает», а падает на телефоне — в
# единственном прогоне на устройствах перед выпуском (CLAUDE.md). Здесь
# её ловит санитайзер в том коммите, который её внёс.
if [ "$PART" -eq 0 ]; then
    echo "==> Тесты под ASan и UBSan..."
    sanitizerReady || exit 1
    "$PROJ/tools/hostcheck/quick.sh" --sanitize > "$OUT/san-game.log" 2>&1 ||
        { echo "✗ Тесты под санитайзерами:"; sanitizerFail "$OUT/san-game.log"; }
    echo "✓ Под ASan и UBSan: $(grep -E 'итог:' "$OUT/san-game.log" | tail -1 | sed 's/^ *итог: //')"
else
    # Часть 5: тесты под ASan прошли долями (части 2–4); soak ниже
    # линкуется с их объектами — собрать их этим деревом.
    echo "==> Объекты игры под ASan и UBSan для soak..."
    sanitizerReady || exit 1
    "$PROJ/tools/hostcheck/quick.sh" --sanitize --build > "$OUT/san-build.log" 2>&1 ||
        { echo "✗ Объекты под санитайзерами не собрались:"; sanitizerFail "$OUT/san-build.log"; }
    echo "✓ Собраны: build/quick-san"
fi

# Soak — минута настоящей сессии: потоковая подгрузка на планировщике
# задач, правки блоков, выгрузка чанков, сохранение и загрузка. Тесты
# так долго и так многопоточно мир не гоняют. Под ASan RSS растёт от
# карантина освобождённой памяти, поэтому рост судится по выделенному
# программой (soak.cpp, SOAK_ASAN: __sanitizer_get_current_allocated_bytes)
# тем же порогом; LeakSanitizer его не заменяет — он видит только
# недостижимое при выходе, а не рост кэшей и очередей.
echo "==> Короткий soak под ASan и UBSan..."
if ! "$CXX" -std=c++20 -O1 "${SAN_FLAGS[@]}" \
        -D__ANDROID__ -DVK_USE_PLATFORM_ANDROID_KHR \
        -DGLM_FORCE_DEPTH_ZERO_TO_ONE -DGLM_ENABLE_EXPERIMENTAL -DENTT_NO_ETO -DHOSTCHECK=1 \
        -I "$SRC_DIR" -I "$PROJ/tools/hostcheck/include" \
        -isystem "$TP/glm" -isystem "$TP/entt/include" -isystem "$TP/tomlplusplus/include" -isystem "$TP/Vulkan-Headers/include" \
        -o "$PROJ/build/quick-san/soak" "$PROJ/tools/soak/soak.cpp" "$PROJ"/build/quick-san/obj/*.o \
        -lz -lpthread -ldl 2> "$OUT/san-soak-build.err"; then
    echo "✗ soak не собрался под санитайзерами:"
    head -20 "$OUT/san-soak-build.err" | sed 's/^/    /'
    exit 1
fi
mkdir -p "$PROJ/build/soak"   # каталог сохранений soak (tools/soak/run.sh)
(cd "$PROJ" && build/quick-san/soak --minutes 1 --quiet) > "$OUT/san-soak.log" 2>&1 ||
    { echo "✗ soak под санитайзерами:"; sanitizerFail "$OUT/san-soak.log"; }
echo "✓ soak под ASan и UBSan: минута сессии, замечаний нет"

# ---- процедурные реки ----
# Компилируем отдельный гидрологический smoke-test поверх тех же
# объектных файлов, что идут в линковку native-lib.
echo "==> Проверка генератора рек..."
if ! "$CXX" -std=c++20 -O1 -g0 \
        -D__ANDROID__ -DVK_USE_PLATFORM_ANDROID_KHR \
        -DGLM_FORCE_DEPTH_ZERO_TO_ONE -DGLM_ENABLE_EXPERIMENTAL -DENTT_NO_ETO -DHOSTCHECK=1 \
        -I "$SRC_DIR" -I "$PROJ/tools/hostcheck/include" \
        -isystem "$TP/glm" -isystem "$TP/entt/include" -isystem "$TP/tomlplusplus/include" -isystem "$TP/Vulkan-Headers/include" \
        -o "$OUT/rivercheck" "$PROJ/tools/rivercheck/rivercheck.cpp" "$OUT"/obj/*.o \
        -lz -lpthread -ldl \
        2> "$OUT/rivercheck-build.err"; then
    echo "✗ rivercheck не собрался:"
    head -30 "$OUT/rivercheck-build.err" | sed 's/^/    /'
    exit 1
fi

if ! "$OUT/rivercheck"; then
    echo "✗ Генератор рек не прошёл проверку"
    exit 1
fi

# ---- один мир на Linux, Windows и ARM64 ----
# Мир по одному зерну одинаков бит в бит на телефоне, Windows и Linux
# (DECISIONS Р2): сохранение — правки поверх генерации по зерну (Р10), и
# мир с другой землёй принял бы их мимо. Правка генератора (world/) —
# полный прогон, и здесь он сверяется с другими целями: tools/worldhash
# одними флагами выпуска под Linux, под MinGW-w64 в Wine и под ARM64 в
# qemu (кодогенерация телефона: там FMA есть всегда). Без набора цели
# она пропускается со словами — пакеты ставит хук сессии
# (.claude/hooks/session-start.sh), те же — у задания windows в build.yml.
WH_TARGETS=(linux)
WH_SKIP=()
if [ -d /usr/lib/gcc/x86_64-w64-mingw32 ] &&
   { command -v wine64 >/dev/null 2>&1 || [ -x /usr/lib/wine/wine64 ]; }; then
    WH_TARGETS+=(windows)
else
    WH_SKIP+=("Windows (нет MinGW-w64 или Wine: g++-mingw-w64-x86-64-posix wine64)")
fi
if command -v qemu-aarch64 >/dev/null 2>&1 && [ -d /usr/aarch64-linux-gnu/lib ]; then
    WH_TARGETS+=(arm64)
else
    WH_SKIP+=("ARM64 (нет qemu-aarch64 или библиотек: qemu-user libc6-arm64-cross libstdc++-13-dev-arm64-cross)")
fi
if [ ${#WH_TARGETS[@]} -gt 1 ]; then
    echo "==> Один мир: ${WH_TARGETS[*]}..."
    if ! "$PROJ/tools/worldhash/run.sh" "${WH_TARGETS[@]}" > "$OUT/worldhash.log" 2>&1; then
        echo "✗ Мир на другой платформе не тот, что на Linux:"
        tail -24 "$OUT/worldhash.log" | sed 's/^/    /'
        exit 1
    fi
    echo "✓ мир одинаков (${WH_TARGETS[*]}): $(grep -m1 'итог' "$OUT/worldhash.log" | sed 's/^ *итог: //')"
fi
for skip in "${WH_SKIP[@]}"; do
    echo "! один мир: пропущено — $skip"
done

# ---- пороги производительности ----
# Генерация чанка (worldmap --stats), меш чанка полигона, такт мира и
# запись (стенд soak --bench, PERF-005): счётные
# величины — точно, время — в долях эталона машины, с запасом на шум
# общего сервера (perf_check.py, опора — perf_budget.tsv). Регрессию
# скорости раньше ловили только руками. Кадр долгой сессии — soak без
# санитайзеров, две минуты (PERF-005). Около четырёх минут.
echo "==> Пороги производительности..."
if ! python3 "$PROJ/tools/hostcheck/perf_check.py" > "$OUT/perf.log" 2>&1; then
    sed 's/^/  /' "$OUT/perf.log" | tail -20
    exit 1
fi
tail -1 "$OUT/perf.log"

# ---- списки исходников у инструментов ----
# Инструменты собирают игру своими списками или всеми объектами сразу,
# а CI их не запускает: забытый в списке файл или сменившийся вызов —
# ошибка здесь (link_tools.sh, его же зовёт quick.sh --tools).
echo "==> Списки исходников инструментов..."
"$PROJ/tools/hostcheck/link_tools.sh" "$OUT/obj" src_ "$OUT/tools" || exit 1

# ---- Java: активность движка и активность игры ----
#
# Java в проекте два класса, и до них не доставала ни одна проверка: собирался он только вместе с APK, то есть в CI и через
# двадцать минут. Опечатка в имени метода стоила бы целого прогона.
#
# Полного android.jar здесь нет — есть заглушки с подписями того, чего
# класс касается (tools/hostcheck/javastub). Этого хватает, чтобы
# поймать опечатку, лишнюю запятую и несовпадение типов.
JAVA_SRC="$PROJ/app/src/main/java"
# Java движка — активность во весь экран, её берут игра и полигон.
JAVA_ENGINE="$PROJ/app/src/main/cpp/src/platform/android/java"
if [ -d "$JAVA_SRC" ] && command -v javac >/dev/null 2>&1; then
    echo "==> Java активности..."
    JAVA_OUT="$OUT/javac"
    rm -rf "$JAVA_OUT"; mkdir -p "$JAVA_OUT"
    if ! javac -nowarn -d "$JAVA_OUT" \
            -sourcepath "$PROJ/tools/hostcheck/javastub:$JAVA_SRC:$JAVA_ENGINE" \
            $(find "$JAVA_SRC" "$JAVA_ENGINE" -name '*.java') > "$OUT/javac.log" 2>&1; then
        echo "✗ Java не собралась:"
        grep -v JAVA_TOOL_OPTIONS "$OUT/javac.log" | head -20 | sed 's/^/    /'
        exit 1
    fi
    CLASSES=$(find "$JAVA_OUT" -name '*.class' | wc -l)
    echo "✓ Классов собрано: $CLASSES, ошибок нет"
elif [ -d "$JAVA_SRC" ]; then
    echo "==> Java активности: пропущено (нет javac)"
fi

# ---- кадр настоящим Vulkan ----
#
# Всё, что выше, проверяет данные и исходный текст. Ни одна из этих
# проверок не заметила, что конвейер объявляет лицевой не ту сторону
# грани: данные были верны, текст выглядел разумно, а мир на
# устройстве был виден изнутри. Заметить это может только настоящий
# Vulkan с настоящими шейдерами — им и заканчиваем.
#
# Драйвера может не быть (сборка на телефоне, чистый образ CI) — тогда
# шаг пропускается, а не валит проверку.
if [ -f /usr/share/vulkan/icd.d/lvp_icd.json ] || [ -n "${VK_ICD_FILENAMES:-}" ]; then
    echo "==> Кадр настоящим Vulkan..."
    if ! "$PROJ/tools/vkcheck/run.sh" --assert-solid > "$OUT/vkcheck.log" 2>&1; then
        echo "✗ Проверка графики не прошла:"
        grep -E "ПРОВАЛ|\[слой\]|error" "$OUT/vkcheck.log" | head -20 | sed 's/^/    /'
        echo "    полный лог: $OUT/vkcheck.log"
        exit 1
    fi
    grep -E "^vkcheck:" "$OUT/vkcheck.log" | sed 's/^/  /'

    # Второй кадр — с НЕБОМ и погодой.
    #
    # Первый рисует небо ровной заливкой: так считаются пиксели
    # геометрии. Из-за этого самый дорогой шейдер кадра — и
    # единственный, где живут тучи и радуга, — не выполнялся здесь ни
    # разу, и всё, что о нём было известно, это что он собрался.
    echo "==> Кадр с небом и погодой..."
    if ! "$PROJ/tools/vkcheck/run.sh" --sky 1 --time 0.30 --yaw 3.14 \
            --pitch 0.25 --cloud 0.75 --rain 0.6 --rainbow 1.0 \
            --wind 6 2 --out "$OUT/weather.ppm" \
            > "$OUT/vkweather.log" 2>&1; then
        echo "✗ Кадр с погодой не нарисовался:"
        grep -E "ПРОВАЛ|\[слой\]|error" "$OUT/vkweather.log" | head -20 | sed 's/^/    /'
        echo "    полный лог: $OUT/vkweather.log"
        exit 1
    fi
    grep -E "^vkcheck: (погода|кадр|пикселей)" "$OUT/vkweather.log" | sed 's/^/  /'

    # ---- Дождь на фоне неба ----
    #
    # Свечение (капли, снег, осколки) не пишет глубину. Пока оно
    # рисовалось до неба, небо его закрашивало: дождь шёл только на
    # фоне земли, а над горизонтом пропадал. Тот же кадр с погодой
    # рисуется с каплями — в игровом порядке и в прежнем, — и оба
    # сравниваются с кадром без капель: в игровом порядке капель
    # видно заметно больше, потому что к ним добавляется всё небо.
    echo "==> Дождь на фоне неба..."
    WEATHER_ARGS=(--sky 1 --time 0.30 --yaw 3.14 --pitch 0.25 --cloud 0.75
                  --rain 0.6 --rainbow 1.0 --wind 6 2)
    if "$PROJ/tools/vkcheck/run.sh" "${WEATHER_ARGS[@]}" --precip rain \
            --out "$OUT/rain_after.ppm" --diff "$OUT/weather.ppm" \
            > "$OUT/vkrain_after.log" 2>&1 &&
       "$PROJ/tools/vkcheck/run.sh" "${WEATHER_ARGS[@]}" --precip rain --precip-before-sky \
            --out "$OUT/rain_before.ppm" --diff "$OUT/weather.ppm" \
            > "$OUT/vkrain_before.log" 2>&1
    then
        rainDiff() {   # $1 — лог кадра: доля отличающихся пикселей
            grep -oE "отличается пикселей [0-9]+ из [0-9]+ \(([0-9.]+)\)" "$1" \
                | grep -oE "[0-9.]+" | sed -n 3p
        }
        AFTER=$(rainDiff "$OUT/vkrain_after.log")
        BEFORE=$(rainDiff "$OUT/vkrain_before.log")
        echo "  vkcheck: капли меняют $AFTER кадра после неба, $BEFORE — до неба"
        # Капли обязаны быть видны вообще, а на фоне неба — дать
        # прибавку не меньше половины: в этом кадре небо занимает
        # больше половины экрана.
        if ! awk -v a="$AFTER" -v b="$BEFORE" 'BEGIN{exit !(a > 0.02 && a > b * 1.5)}'; then
            echo "✗ Дождь не виден на фоне неба: после неба $AFTER, до неба $BEFORE"
            exit 1
        fi
        echo "✓ Дождь рисуется поверх неба"
    else
        echo "✗ Кадр с дождём не нарисовался:"
        grep -hE "ПРОВАЛ|\[слой\]|error" "$OUT/vkrain_after.log" "$OUT/vkrain_before.log" \
            | head -20 | sed 's/^/    /'
        exit 1
    fi

    # ---- Режимы графики ----
    #
    # Каждый режим раздела «Графика» обязан менять кадр — и менять так,
    # как обещано: тени затемняют, MSAA и FXAA трогают только края,
    # внутреннее разрешение не меняет размер кадра, небо Low снимает
    # облака, яркость светлит. Рисуется тем же кодом, что в игре:
    # vk::SceneTarget, render::CompositePass, render::ShadowMap,
    # render::computeShadowCascades, render::applyGraphicsUbo.
    echo "==> Режимы графики..."
    GFX_ARGS=(--size 600 380 --time 0.35)
    vkg() {   # $1 — имя, дальше — ключи vkcheck
        local name="$1"; shift
        "$PROJ/tools/vkcheck/run.sh" "$@" --out "$OUT/gfx_$name.ppm" \
            > "$OUT/vkgfx_$name.log" 2>&1
    }
    gfxLuma() { grep -oE "средняя яркость нижней половины кадра: [0-9.]+" "$OUT/vkgfx_$1.log" | grep -oE "[0-9.]+$"; }
    gfxDiff() {   # $1 — имя, $2 — поле: 3 доля, 4 среднее |д|
        grep -oE "отличается пикселей [0-9]+ из [0-9]+ \(([0-9.]+)\), среднее \|д\| [0-9.]+" \
            "$OUT/vkgfx_$1.log" | grep -oE "[0-9.]+" | sed -n "${2}p"
    }
    gfxFail() { echo "✗ $1"; grep -hE "ПРОВАЛ|\[слой\]|error" "$OUT"/vkgfx_*.log | head -10 | sed 's/^/    /'; exit 1; }
    B="$OUT/gfx_base.ppm"
    vkg base "${GFX_ARGS[@]}" || gfxFail "базовый кадр режимов не нарисовался"
    grep -q "проход теней — каскадов 0, чанков 0" "$OUT/vkgfx_base.log" ||
        gfxFail "тени выключены, а проход теней что-то рисует"
    vkg shadows "${GFX_ARGS[@]}" --shadows medium --diff "$B" || gfxFail "кадр с тенями не нарисовался"
    vkg msaa    "${GFX_ARGS[@]}" --msaa 4 --diff "$B"         || gfxFail "кадр с MSAA не нарисовался"
    vkg fxaa    "${GFX_ARGS[@]}" --fxaa 1 --diff "$B"         || gfxFail "кадр с FXAA не нарисовался"
    vkg scale   "${GFX_ARGS[@]}" --scale 50 --diff "$B"       || gfxFail "кадр с разрешением 50% не нарисовался"
    vkg aooff   "${GFX_ARGS[@]}" --ao off --diff "$B"         || gfxFail "кадр без затенения углов не нарисовался"
    vkg bright  "${GFX_ARGS[@]}" --brightness 1.2 --diff "$B" || gfxFail "кадр с яркостью не нарисовался"
    SKY_ARGS=(--size 600 380 --sky 1 --time 0.30 --yaw 3.14 --pitch 0.25 --cloud 0.75)
    vkg skyhigh "${SKY_ARGS[@]}" || gfxFail "кадр с небом High не нарисовался"
    vkg skylow  "${SKY_ARGS[@]}" --sky-quality low --diff "$OUT/gfx_skyhigh.ppm" ||
        gfxFail "кадр с небом Low не нарисовался"
    # Живая вода — тумблер тяжёлой нагрузки: на быстрой реке мира vkcheck
    # рябь, струи и пена меняют воду; без него вода — гладь. Место —
    # порог реки в мире 12648430: сдвинет генератор реку — найти новый.
    WATER_ARGS=(--size 600 380 --pos 560 -905 --height 4 --yaw 2.2 --pitch -0.55 --time 0.35 --viewdist 3)
    vkg watercalm "${WATER_ARGS[@]}" --live-water 0 || gfxFail "кадр с гладкой водой не нарисовался"
    vkg waterlive "${WATER_ARGS[@]}" --live-water 1 --diff "$OUT/gfx_watercalm.ppm" ||
        gfxFail "кадр с живой водой не нарисовался"

    SH_CHUNKS=$(grep -oE "проход теней — каскадов 2, чанков [0-9]+" "$OUT/vkgfx_shadows.log" | grep -oE "[0-9]+$")
    L0=$(gfxLuma base); LS=$(gfxLuma shadows); LA=$(gfxLuma aooff); LB=$(gfxLuma bright)
    echo "  vkcheck: яркость низа — без теней $L0, с тенями $LS, без углов $LA, яркость 1.2 — $LB"
    echo "  vkcheck: доля кадра — тени $(gfxDiff shadows 3), MSAA $(gfxDiff msaa 3)" \
         "(среднее $(gfxDiff msaa 4)), FXAA $(gfxDiff fxaa 3) (среднее $(gfxDiff fxaa 4))," \
         "50% $(gfxDiff scale 3), небо Low $(gfxDiff skylow 3), живая вода $(gfxDiff waterlive 3)"
    [ -n "$SH_CHUNKS" ] && [ "$SH_CHUNKS" -gt 0 ] || gfxFail "тени Medium: два каскада и хоть один чанк в карте"
    awk -v a="$L0" -v b="$LS" 'BEGIN{exit !(b < a - 0.005)}' || gfxFail "тени не затемнили кадр ($L0 -> $LS)"
    # Затенение углов — тонкое: светлеют только углы и стыки, поэтому
    # проверяется и направление (светлее), и то, что задето заметно.
    awk -v a="$L0" -v b="$LA" -v d="$(gfxDiff aooff 3)" 'BEGIN{exit !(b > a && d > 0.02)}' ||
        gfxFail "без затенения углов кадр не посветлел ($L0 -> $LA)"
    awk -v a="$L0" -v b="$LB" 'BEGIN{exit !(b > a + 0.02)}'  || gfxFail "яркость 1.2 не посветлила кадр ($L0 -> $LB)"
    grep -q "отсчётов 4" "$OUT/vkgfx_msaa.log" || gfxFail "MSAA 4x: в проходе сцены не 4 отсчёта"
    # Сглаживание трогает края, а не всё: меняется заметная, но малая
    # доля кадра, и в среднем чуть-чуть.
    awk -v d="$(gfxDiff msaa 3)" -v m="$(gfxDiff msaa 4)" 'BEGIN{exit !(d > 0.005 && d < 0.5 && m < 8)}' ||
        gfxFail "MSAA меняет не только края"
    awk -v d="$(gfxDiff fxaa 3)" -v m="$(gfxDiff fxaa 4)" 'BEGIN{exit !(d > 0.002 && d < 0.5 && m < 8)}' ||
        gfxFail "FXAA меняет не только края"
    grep -q "сцена 300x190 (50%) на кадре 600x380" "$OUT/vkgfx_scale.log" ||
        gfxFail "разрешение 50%: сцена не 300x190 при кадре 600x380"
    awk -v d="$(gfxDiff scale 3)" 'BEGIN{exit !(d > 0.05)}' || gfxFail "разрешение 50% не изменило кадр"
    awk -v d="$(gfxDiff skylow 3)" 'BEGIN{exit !(d > 0.05)}' || gfxFail "небо Low не отличается от High"
    grep -q "живая вода да" "$OUT/vkgfx_waterlive.log" && grep -q "живая вода нет" "$OUT/vkgfx_watercalm.log" ||
        gfxFail "тумблер живой воды не дошёл до кадра"
    awk -v d="$(gfxDiff waterlive 3)" 'BEGIN{exit !(d > 0.02)}' || gfxFail "живая вода не отличается от глади"
    echo "✓ Режимы графики: тени, MSAA, FXAA, разрешение, углы, яркость, небо, живая вода"

    # ---- Третий кадр: НОЧЬ и факел ----
    #
    # У блоков с самого начала были isEmissive и lightLevel, а читать
    # их было некому: ночью и в пещере фонарь светил ровно столько же,
    # сколько булыжник. Проверить «светит» можно только светом — то
    # есть двумя одинаковыми кадрами, в одном из которых факел есть.
    echo "==> Ночь: без факела и с факелом..."
    lumaOf() {   # $1 — лог кадра
        grep -oE "средняя яркость нижней половины кадра: [0-9.]+" "$1" \
            | grep -oE "[0-9.]+$"
    }
    VK_NIGHT_ARGS=(--time 0.0 --pitch -0.75 --height 3)
    if "$PROJ/tools/vkcheck/run.sh" "${VK_NIGHT_ARGS[@]}" \
            --out "$OUT/night.ppm" > "$OUT/vknight.log" 2>&1 &&
       "$PROJ/tools/vkcheck/run.sh" "${VK_NIGHT_ARGS[@]}" --torch 1.0 \
            --out "$OUT/torch.ppm" > "$OUT/vktorch.log" 2>&1
    then
        DARK=$(lumaOf "$OUT/vknight.log")
        LIT=$(lumaOf "$OUT/vktorch.log")
        grep -E "^vkcheck: факел" "$OUT/vktorch.log" | sed 's/^/  /'
        echo "  vkcheck: ночь без факела $DARK, с факелом $LIT"
        # Порог с запасом: замер даёт 0.213 против 0.353, то есть
        # +66%. Требуем хотя бы +20% — меньше значило бы, что свет
        # где-то по дороге потерялся.
        if ! awk -v a="$DARK" -v b="$LIT" 'BEGIN{exit !(b > a * 1.20)}'; then
            echo "✗ Факел не светит: ночью с ним не светлее, чем без него"
            exit 1
        fi
        echo "✓ Факел освещает ночь"
    else
        echo "✗ Ночные кадры не нарисовались:"
        tail -5 "$OUT/vknight.log" "$OUT/vktorch.log" 2>/dev/null | sed 's/^/    /'
        exit 1
    fi

    # ---- Четвёртый и пятый кадры: КРАПЧАТОСТЬ БЛОКОВ ----
    #
    # Утверждение «отклонение цвета зависит от зерна мира и только от
    # него» — про ПАРУ кадров, и по одному кадру его не проверить.
    # Здесь их три, и каждый закрывает свою половину:
    #
    #   один мир дважды      -> обязаны совпасть ДО ПИКСЕЛЯ;
    #   другое зерно         -> обязаны разойтись, но чуть-чуть.
    #
    # Рельеф во всех трёх один и тот же: зерно крапчатости разводится
    # с зерном мира отдельным ключом. Иначе «цвет стал другим» не
    # отличить от «мир стал другим».
    #
    # Кадр мелкий намеренно: считается он процессором, а решают здесь
    # отношения, а не разрешение.
    echo "==> Крапчатость блоков: тот же мир, другое зерно..."
    TINT_ARGS=(--size 420 260 --pos 33.6 -2.7 --yaw 1.2 --pitch -0.10)
    if "$PROJ/tools/vkcheck/run.sh" "${TINT_ARGS[@]}" --tintseed 1             --out "$OUT/tint_a.ppm" > "$OUT/vktint_a.log" 2>&1 &&
       "$PROJ/tools/vkcheck/run.sh" "${TINT_ARGS[@]}" --tintseed 1             --out "$OUT/tint_b.ppm" --diff "$OUT/tint_a.ppm"             > "$OUT/vktint_b.log" 2>&1 &&
       "$PROJ/tools/vkcheck/run.sh" "${TINT_ARGS[@]}" --tintseed 77             --out "$OUT/tint_c.ppm" --diff "$OUT/tint_a.ppm"             > "$OUT/vktint_c.log" 2>&1
    then
        diffOf() {   # $1 — лог кадра, $2 — номер поля
            grep -oE "отличается пикселей [0-9]+ из [0-9]+ \(([0-9.]+)\), среднее \|д\| [0-9.]+, наибольшее \|д\| [0-9]+" "$1" \
                | grep -oE "[0-9.]+" | sed -n "${2}p"
        }
        SAME=$(diffOf "$OUT/vktint_b.log" 3)
        OTHER=$(diffOf "$OUT/vktint_c.log" 3)
        MEAN=$(diffOf "$OUT/vktint_c.log" 4)
        MAX=$(diffOf "$OUT/vktint_c.log" 5)
        echo "  vkcheck: то же зерно — отличается $SAME кадра;" \
             "другое зерно — $OTHER, среднее |д| $MEAN, наибольшее $MAX"

        # 1. Один мир — один вид. Ни одного пикселя мимо.
        if ! awk -v a="$SAME" 'BEGIN{exit !(a == 0)}'; then
            echo "✗ Один и тот же мир нарисовался по-разному:"
            echo "  крапчатость обязана считаться из координат и зерна,"
            echo "  а не из чего-то, что меняется между кадрами"
            exit 1
        fi
        # 2. Другое зерно — другая крапчатость. Замер даёт 0.67 кадра;
        #    требуем хотя бы десятую часть — меньше значило бы, что
        #    зерно по дороге потерялось и красит одна константа.
        if ! awk -v a="$OTHER" 'BEGIN{exit !(a > 0.10)}'; then
            echo "✗ Зерно ни на что не влияет: два мира покрашены одинаково"
            exit 1
        fi
        # 3. И при этом НЕБОЛЬШАЯ. Замер даёт среднее 2.8 и предел 14
        #    из 255; потолок с запасом — 8 и 30. Выше — это уже не
        #    колебание оттенка, а другой цвет.
        if ! awk -v m="$MEAN" -v x="$MAX" 'BEGIN{exit !(m < 8.0 && x < 30)}'; then
            echo "✗ Крапчатость слишком крупная: среднее $MEAN, предел $MAX из 255"
            exit 1
        fi
        echo "✓ Крапчатость зависит от зерна, повторяется и невелика"
    else
        echo "✗ Кадры крапчатости не нарисовались:"
        tail -5 "$OUT"/vktint_*.log 2>/dev/null | sed 's/^/    /'
        exit 1
    fi

    # ---- Опорные кадры ----
    #
    # Сцена × погода × время суток × уровень графики — попарно, и два
    # рискованных сочетания (tools/vkcheck/refs.py): каждый кадр
    # сверяется с опорой числами — средние цвета клеток, яркость,
    # подробности — с допуском. Ловит то, что шаги выше не меряют:
    # сдвиг картинки целиком на одном уровне графики, в одно время
    # суток, в одной погоде. Опора — tools/vkcheck/refs.tsv; картинка
    # поменялась намеренно — refs.py --update и сказать в коммите,
    # почему. Около трёх минут.
    echo "==> Опорные кадры..."
    if ! python3 "$PROJ/tools/vkcheck/refs.py" > "$OUT/vkrefs.log" 2>&1; then
        sed 's/^/  /' "$OUT/vkrefs.log" | tail -30
        exit 1
    fi
    tail -1 "$OUT/vkrefs.log"

    # ---- Кадр самой игры со слоем проверки ----
    #
    # vkcheck рисует кадр своим путём, и две ошибки кадра игры он не
    # видел: конвейеры сцены, собранные под проход экрана, рисовали в
    # несовместимый проход своей картинки сцены, а в вершинные буферы
    # копировали без права на это. Здесь игра собирается для компьютера
    # без SDL (tools/desktop, VOXEL_DESKTOP_SDL=OFF) и играет кадры на
    # поверхности без экрана (VK_EXT_headless_surface): главное меню с
    # миром — сцена в свою картинку, сведение, существа, интерфейс.
    # Любая ошибка слоя проверки — провал.
    if command -v cmake >/dev/null 2>&1; then
        echo "==> Кадр игры без окна со слоем проверки..."
        GAME_BUILD="$PROJ/build/game-headless"
        GEN=""
        command -v ninja >/dev/null 2>&1 && GEN="-G Ninja"
        if ! { cmake -S "$PROJ/tools/desktop" -B "$GAME_BUILD" $GEN \
                   -DVOXEL_DESKTOP_SDL=OFF -DCMAKE_BUILD_TYPE= \
                   -DCMAKE_CXX_COMPILER="$CXX" -DCMAKE_C_COMPILER="$CC" \
                   -DCMAKE_CXX_FLAGS="-O1 -g0" >/dev/null &&
               cmake --build "$GAME_BUILD" --parallel "$NPROC"; } > "$OUT/game-headless-build.log" 2>&1; then
            echo "✗ Игра для прогона без окна не собралась:"
            grep -E "error|undefined" "$OUT/game-headless-build.log" | head -20 | sed 's/^/    /'
            exit 1
        fi
        rm -rf "$OUT/game-data"
        if ! VK_ICD_FILENAMES="${VK_ICD_FILENAMES:-/usr/share/vulkan/icd.d/lvp_icd.json}" \
                "$GAME_BUILD/galdhold" --headless 200 --assets "$OUT" \
                --assets "$PROJ/app/src/main/data" --data "$OUT/game-data" \
                > "$OUT/game-headless.log" 2>&1; then
            echo "✗ Кадр игры без окна:"
            grep -E "^без окна:|\[vk\]" "$OUT/game-headless.log" | head -10 | sed 's/^/    /'
            echo "    полный лог: $OUT/game-headless.log"
            exit 1
        fi
        LAYER=""
        [ -f /usr/share/vulkan/explicit_layer.d/VkLayer_khronos_validation.json ] ||
            LAYER=" (слоя проверки нет: apt-get install -y vulkan-validationlayers)"
        echo "✓ $(grep -E '^без окна:' "$OUT/game-headless.log")$LAYER"

        # ---- Потеря устройства Vulkan ----
        #
        # Сброс драйвера (VK_ERROR_DEVICE_LOST) прежде останавливал кадры
        # навсегда — замершая картинка (WINDOWS_PRODUCT_AUDIT.md, Н14).
        # Сборка без окна для проверок теряет устройство каждые 70 кадров
        # (--lose-device-at, только с VOXEL_TEST_HOOKS): первые две
        # потери игра обязана пережить — мир в слот, графика заново, кадры
        # дальше, слой проверки молчит; третья — сказать игроку и выйти.
        echo "==> Потеря устройства Vulkan..."
        LOST="$OUT/game-devlost"
        rm -rf "$LOST"; mkdir -p "$LOST"
        printf '[Game]\nlog_to_file=1\n' > "$LOST/settings.cfg"
        VK_ICD_FILENAMES="${VK_ICD_FILENAMES:-/usr/share/vulkan/icd.d/lvp_icd.json}" \
            "$GAME_BUILD/galdhold" --headless 400 --lose-device-at 70 --assets "$OUT" \
            --assets "$PROJ/app/src/main/data" --data "$LOST" > "$OUT/game-devlost.log" 2>&1
        LOST_CODE=$?
        REBUILT=$(grep -c "графика собрана заново после потери устройства" "$LOST/galdhold.log" 2>/dev/null)
        if [ "$LOST_CODE" -ne 4 ] || [ "${REBUILT:-0}" -ne 2 ] ||
           ! grep -q "устройство потеряно 3 раз за запуск — игроку сказано, выход" "$LOST/galdhold.log" ||
           grep -q "графика не собралась" "$LOST/galdhold.log" ||
           ! grep -qE "^без окна:.*ошибок слоя проверки 0" "$OUT/game-devlost.log"; then
            echo "✗ Потеря устройства: код $LOST_CODE (ждали 4), собрано заново ${REBUILT:-0} раз (ждали 2)"
            grep -E "потеряно|собрана заново|игроку:" "$LOST/galdhold.log" 2>/dev/null | head -8 | sed 's/^/    /'
            grep -E "^без окна:" "$OUT/game-devlost.log" | sed 's/^/    /'
            exit 1
        fi
        echo "✓ потеря устройства: две пережиты (графика собрана заново), третья — слова игроку и выход; $(grep -E '^без окна:' "$OUT/game-devlost.log" | sed 's/^без окна: //')"

        # ---- Сочетания настроек ----
        #
        # ROADMAP 4.2, шаги 3, 4, 8: игра без окна сама меняет настройки
        # тем же путём, что меню (config::SettingsSweep, --settings-sweep,
        # только с VOXEL_TEST_HOOKS): все пресеты, каждая пара значений
        # графики и интерфейса хоть раз (попарно), крайности туда-обратно
        # — и всё это пять раз. Провал — ошибка слоя проверки (пересборка
        # ресурсов при смене), прогон не дошёл до конца или два последних
        # прохода прибавили занятой кучи больше 2 × SettingsSweep::LEAK_MB
        # (меньшее из двух замеров над меньшим из двух до них; утечка при
        # пересоздании).
        echo "==> Сочетания настроек..."
        SWEEP="$OUT/game-settings"
        rm -rf "$SWEEP"; mkdir -p "$SWEEP"
        printf '[Game]\nlog_to_file=1\n' > "$SWEEP/settings.cfg"
        VK_ICD_FILENAMES="${VK_ICD_FILENAMES:-/usr/share/vulkan/icd.d/lvp_icd.json}" \
            "$GAME_BUILD/galdhold" --headless 40000 --settings-sweep --assets "$OUT" \
            --assets "$PROJ/app/src/main/data" --data "$SWEEP" > "$OUT/game-settings.log" 2>&1
        SWEEP_CODE=$?
        if [ "$SWEEP_CODE" -ne 0 ] ||
           ! grep -q "развёртка настроек: шагов [0-9]* пройдено" "$SWEEP/galdhold.log" ||
           grep -q "развёртка настроек: ПРОВАЛ" "$SWEEP/galdhold.log" ||
           ! grep -qE "^без окна:.*ошибок слоя проверки 0" "$OUT/game-settings.log"; then
            echo "✗ Сочетания настроек: код $SWEEP_CODE"
            grep -E "^без окна:" "$OUT/game-settings.log" | sed 's/^/    /'
            grep -E "развёртка настроек: (ПРОВАЛ|шаг [0-9]+ из)" "$SWEEP/galdhold.log" 2>/dev/null |
                tail -3 | sed 's/^/    /'
            echo "    журнал: $SWEEP/galdhold.log"
            exit 1
        fi
        echo "✓ $(grep -oE "развёртка настроек: шагов [0-9]+ пройдено.*" "$SWEEP/galdhold.log" | head -1); $(grep -E '^без окна:' "$OUT/game-settings.log" | sed 's/^без окна: //')"
        # Перезапуск (шаг 4): тот же каталог — мир, сохранённый при выходе
        # из развёртки, и настройки не по умолчанию поверх записанных
        # (позже в файле — прав). Игра обязана продолжить мир, прочитать
        # и применить настройки, и слой проверки молчит.
        printf 'ui_scale=1.3000\nlanguage=ru\njoystick_left=0\ngraphics_preset=custom\nanti_aliasing=msaa4\nshadows=off\nview_distance=6\n' \
            >> "$SWEEP/settings.cfg"
        VK_ICD_FILENAMES="${VK_ICD_FILENAMES:-/usr/share/vulkan/icd.d/lvp_icd.json}" \
            "$GAME_BUILD/galdhold" --headless 120 --assets "$OUT" \
            --assets "$PROJ/app/src/main/data" --data "$SWEEP" > "$OUT/game-settings2.log" 2>&1
        SWEEP_CODE=$?
        if [ "$SWEEP_CODE" -ne 0 ] || ! grep -q "Load OK" "$OUT/game-settings2.log" ||
           ! grep -qE "графика: пресет custom.*сглаживание msaa4.*тени off" "$OUT/game-settings2.log" ||
           ! grep -qE "^без окна:.*ошибок слоя проверки 0" "$OUT/game-settings2.log"; then
            echo "✗ Перезапуск с прежними настройками: код $SWEEP_CODE"
            grep -E "^без окна:|Load|Settings" "$OUT/game-settings2.log" | head -5 | sed 's/^/    /'
            exit 1
        fi
        echo "✓ перезапуск: мир продолжен, настройки прочитаны и применены; $(grep -E '^без окна:' "$OUT/game-settings2.log" | sed 's/^без окна: //')"

        # ---- Лестница графики на lavapipe ----
        #
        # Автонастройка и страж 30 кадров (DECISIONS.md, Р15) снимают
        # ступени лестницы по порядку, и каждая обязана делать кадр не
        # дороже: ступень, после которой кадр дороже, страж снимет — и
        # кадров станет меньше. Развёртка (render::LadderSweep) рисует
        # кадр игры на каждой глубине от High по умолчанию и пишет
        # таблицу; на телефоне та же таблица — цена ступеней на
        # настоящем GPU (TODO.md). Около 40 секунд; при спорном итоге —
        # повторный прогон, ещё столько же.
        echo "==> Лестница графики на lavapipe..."
        # $1 — номер прогона: свой каталог данных и свой журнал.
        ladderRun() {
            local data="$OUT/game-ladder$1"
            rm -rf "$data"; mkdir -p "$data"
            printf '[Game]\nlog_to_file=1\n\n[Render]\ngraphics_ladder_sweep=1\nexit_after_sweep=1\n' \
                > "$data/settings.cfg"
            VK_ICD_FILENAMES="${VK_ICD_FILENAMES:-/usr/share/vulkan/icd.d/lvp_icd.json}" \
                "$GAME_BUILD/galdhold" --headless 20000 --assets "$OUT" \
                --assets "$PROJ/app/src/main/data" --data "$data" \
                > "$OUT/game-ladder$1.log" 2>&1
        }
        ladderPassed() { grep -q "развёртка лестницы: каждая ступень не дороже предыдущей" "$OUT/game-ladder$1.log"; }
        # Глубины из строк ПРОВАЛ: «… дороже предыдущей: 19 (sky low)».
        ladderBad() { grep -E "развёртка лестницы: ПРОВАЛ" "$OUT/game-ladder$1.log" | grep -oE "[0-9]+ \(" | grep -oE "[0-9]+" | sort -u; }
        ladderFail() {
            echo "✗ Лестница графики: $1"
            grep -hE "развёртка лестницы|^\[.\] +[0-9]+  |^без окна:" "$OUT"/game-ladder[12].log | sed 's/^/    /'
            exit 1
        }
        ladderRun 1 || ladderFail "прогон игры без окна не дошёл до конца (журнал: $OUT/game-ladder1.log)"
        LADDER_LOG="$OUT/game-ladder1.log"
        if ! ladderPassed 1; then
            # Время на lavapipe шумит вместе с нагрузкой машины, а дорогая
            # ступень — свойство лестницы: она повторяется. Провал — только
            # ступень, названная и повторным прогоном.
            echo "  первый прогон назвал глубины: $(ladderBad 1 | tr '\n' ' ')— меряю ещё раз"
            ladderRun 2 || ladderFail "повторный прогон игры без окна не дошёл до конца"
            LADDER_LOG="$OUT/game-ladder2.log"
            if ! ladderPassed 2; then
                BOTH=$(comm -12 <(ladderBad 1) <(ladderBad 2) | tr '\n' ' ')
                if [ -n "$BOTH" ]; then
                    ladderFail "оба прогона назвали глубины: $BOTH— ступень дороже предыдущей или без замера"
                fi
            fi
            echo "  в повторе не подтвердилось — шум замера"
        fi
        LADDER_STEPS=$(grep -oE "развёртка лестницы: ступеней в лестнице: [0-9]+" "$LADDER_LOG" | grep -oE "[0-9]+$")
        LADDER_TOP=$(grep -oE "выбранная графика +[0-9.]+" "$LADDER_LOG" | grep -oE "[0-9.]+$")
        LADDER_LOW=$(grep -oE "^\[I\] +[0-9]+  .* [0-9.]+ мс +[-+]" "$LADDER_LOG" | tail -1 | grep -oE "[0-9.]+ мс" | grep -oE "[0-9.]+")
        # Пустая лестница проходит «не дороже» ни о чём: у High по
        # умолчанию ступени есть всегда.
        if [ "${LADDER_STEPS:-0}" -lt 1 ]; then
            echo "✗ Лестница графики: у High по умолчанию нет ни одной ступени"
            exit 1
        fi
        echo "✓ Лестница графики: ступеней в лестнице ${LADDER_STEPS}, кадр от ${LADDER_TOP} до ${LADDER_LOW} мс, ни одна не дороже предыдущей"

        # ---- Заметность лестницы на lavapipe ----
        #
        # Лестница снимает сперва то, что глаз почти не видит (Р15). Цену
        # ступени хост мерит неверно, заметность — нет: это разница самих
        # кадров. Развёртка заметности (render::LadderLook) снимает кадр
        # выбранной графики и с каждой ступенью в четырёх сценах — день и
        # вечер у деревни, ночь с факелами и дождём, лес (ответ автора
        # 24 октября 2026), — пока мир стоит. Провал — повтор кадра
        # разошёлся с первым (замер шумит), ступень не снята или ранняя
        # ступень во всех сценах заметнее поздней. Около двух минут.
        echo "==> Заметность лестницы на lavapipe..."
        LOOK="$OUT/game-look"
        rm -rf "$LOOK"; mkdir -p "$LOOK"
        printf '[Game]\nlog_to_file=1\n\n[Render]\ngraphics_ladder_look=1\nexit_after_sweep=1\n' \
            > "$LOOK/settings.cfg"
        if ! VK_ICD_FILENAMES="${VK_ICD_FILENAMES:-/usr/share/vulkan/icd.d/lvp_icd.json}" \
                "$GAME_BUILD/galdhold" --headless 40000 --assets "$OUT" \
                --assets "$PROJ/app/src/main/data" --data "$LOOK" > "$OUT/game-look.log" 2>&1; then
            echo "✗ Заметность лестницы: прогон игры без окна не дошёл до конца (журнал: $OUT/game-look.log)"
            exit 1
        fi
        if ! grep -q "заметность лестницы: ни одна ступень не заметнее" "$OUT/game-look.log"; then
            echo "✗ Заметность лестницы:"
            grep -hE "заметность лестницы|^\[.\] +[0-9]+  |контрольный повтор" "$OUT/game-look.log" |
                head -40 | sed 's/^/    /'
            echo "    снимки: $LOOK/ladder_look"
            exit 1
        fi
        LOOK_STEPS=$(grep -oE "заметность лестницы: ступеней в лестнице: [0-9]+" "$OUT/game-look.log" | grep -oE "[0-9]+$")
        echo "✓ Заметность лестницы: ступеней ${LOOK_STEPS}, сцен 4, повтор кадра совпал, ни одна ступень не заметнее более поздней во всех сценах"
    else
        echo "==> Кадр игры без окна: пропущено (нет cmake)"
    fi
else
    echo "==> Кадр настоящим Vulkan: пропущено (нет программного драйвера;"
    echo "    apt-get install -y mesa-vulkan-drivers vulkan-validationlayers)"
fi
