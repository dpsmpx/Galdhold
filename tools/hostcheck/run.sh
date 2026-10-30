#!/usr/bin/env bash
# ============================================================
# hostcheck — вход проверок Galdhold: обёртка над DP Verify
# (DECISIONS.md, Р21; копия — tools/dpv/, профиль — tools/dpverify.toml).
# Предметная часть — tools/hostcheck/hostcheck.sh: зависимости, списки
# исходников и CMake, компиляция и линковка, шейдеры, тесты,
# санитайзеры, кадры Vulkan, полигон.
#
#   ./tools/hostcheck/run.sh            — всё: dpv run full
#   ./tools/hostcheck/run.sh --ci       — то же на закоммиченном дереве;
#                                         пропуск — провал (перед вливанием)
#   ./tools/hostcheck/run.sh --ci --part N — часть N из 5 того же прогона
#                                         (N = 1…5; поручение автора
#                                         28 октября 2026): команда сессии
#                                         идёт не дольше 2 ч. Каждая часть —
#                                         dpv run full --ci со статикой и
#                                         своей долей hostcheck.sh; пять
#                                         зелёных на одном коммите — то же,
#                                         что прогон целиком (docs/PROCESS.md,
#                                         «Полный прогон по частям»)
#   ./tools/hostcheck/run.sh --affected — по изменениям: dpv run affected —
#                                         статика DP Verify и
#                                         hostcheck.sh --affected (выбор —
#                                         affected.py, класс задачи — в итоге)
#   ./tools/hostcheck/run.sh --engine   — dpv run static, затем
#   ./tools/hostcheck/run.sh --game       hostcheck.sh с теми же ключами
#   ./tools/hostcheck/run.sh --syntax
#   ./tools/hostcheck/run.sh --tsan     — сразу hostcheck.sh (с --engine
#   ./tools/hostcheck/run.sh --deps       или --game — его часть): ThreadSanitizer,
#   ./tools/hostcheck/run.sh --coverage   зависимости, покрытие (llvm-cov,
#   ./tools/hostcheck/run.sh --tidy       без порога), clang-tidy
#   ./tools/hostcheck/run.sh --brief    — с любым ключом. Итог на экран
#                                         даёт DP Verify, его журналы —
#                                         build/dpv/last/; hostcheck.sh
#                                         целиком — build/logs/. Для прямых
#                                         вызовов hostcheck.sh — brief.py
#
# Код возврата — DP Verify: 0 — пройдено, 1 — есть ✗, 2 — неверный
# вызов или профиль, 3 — сбой DP Verify; у прямых вызовов hostcheck.sh —
# его код.
# ============================================================
set -u

PROJ="$(cd "$(dirname "$0")/../.." && pwd)"
DPV=("${PYTHON:-python3}" "$PROJ/tools/dpv/dpv")
HC="$PROJ/tools/hostcheck/hostcheck.sh"
cd "$PROJ" || exit 3

BRIEF=0
AFFECTED=0
CI=0
DIRECT=0
PARTS=()
PART=""
NEXT_IS_PART=0
for arg in "$@"; do
    if [ "$NEXT_IS_PART" -eq 1 ]; then PART="$arg"; NEXT_IS_PART=0; continue; fi
    case "$arg" in
        --brief)    BRIEF=1 ;;
        --affected) AFFECTED=1 ;;
        --ci)       CI=1 ;;
        --part)     NEXT_IS_PART=1 ;;
        --engine|--game|--syntax) PARTS+=("$arg") ;;
        --tsan|--deps|--coverage|--tidy) DIRECT=1; PARTS+=("$arg") ;;
        -h|--help)  sed -n '2,40p' "$0"; exit 0 ;;
        *) echo "hostcheck: неизвестный ключ $arg (есть --affected, --ci, --part N, --engine, --game, --syntax, --tsan, --deps, --coverage, --tidy, --brief)"; exit 2 ;;
    esac
done
if [ "$NEXT_IS_PART" -eq 1 ] || { [ -n "$PART" ] && { [ "$CI" -eq 0 ] || ! [[ "$PART" =~ ^[1-5]$ ]]; }; }; then
    echo "hostcheck: --part N — только с --ci, N от 1 до 5"
    exit 2
fi
if [ $((AFFECTED + CI)) -gt 1 ] || { [ $((AFFECTED + CI)) -eq 1 ] && [ "${#PARTS[@]}" -gt 0 ]; }; then
    echo "hostcheck: --affected и --ci — без других ключей, кроме --brief"
    exit 2
fi

# hostcheck.sh напрямую: целиком на экран или кратко через brief.py.
hostcheck() {
    if [ "$BRIEF" -eq 1 ]; then
        exec python3 "$PROJ/tools/hostcheck/brief.py" hostcheck "$HC" "$@"
    fi
    exec "$HC" "$@"
}

if [ "$DIRECT" -eq 1 ]; then
    hostcheck "${PARTS[@]}"
elif [ "$AFFECTED" -eq 1 ]; then
    exec "${DPV[@]}" run affected
elif [ "$CI" -eq 1 ] && [ -n "$PART" ]; then
    # Часть — тем же DP Verify: статика целиком (секунды), hostcheck.sh —
    # своей долей; брать её ему из окружения — других путей у команды
    # профиля нет.
    echo "hostcheck: часть $PART из 5 полного прогона"
    HOSTCHECK_PART="$PART" exec "${DPV[@]}" run full --ci
elif [ "$CI" -eq 1 ]; then
    exec "${DPV[@]}" run full --ci
elif [ "${#PARTS[@]}" -gt 0 ]; then
    "${DPV[@]}" run static || exit $?
    hostcheck "${PARTS[@]}"
else
    exec "${DPV[@]}" run full
fi
