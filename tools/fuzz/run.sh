#!/usr/bin/env bash
# ============================================================
# Фаззинг загрузчика сохранений и разбора TOML (tools/fuzz/fuzz_save.cpp;
# ROADMAP «Полнота проверок»).
#
#   tools/fuzz/run.sh [секунд]        — по умолчанию 120
#
# Собирает цель (quick.sh --fuzz: объекты игры под ASan и UBSan и с
# покрытием libFuzzer), пишет семена — настоящий мир текущего формата,
# — и гоняет фаззер. Корпус копится в build/fuzz/corpus между прогонами;
# находка — файл в build/fuzz/ (crash-…, oom-…, leak-…, timeout-…) и
# код 1: повторить — build/quick-fuzz/fuzz_save <файл>.
# ============================================================
set -u
PROJ="$(cd "$(dirname "$0")/../.." && pwd)"
SECONDS_TO_RUN="${1:-120}"
OUT="$PROJ/build/fuzz"

mkdir -p "$OUT"
"$PROJ/tools/hostcheck/quick.sh" --fuzz > "$OUT/build.log" 2>&1 || {
    echo "✗ цель фаззинга не собралась:"; tail -20 "$OUT/build.log" | sed 's/^/    /'; exit 1; }
BIN="$PROJ/build/quick-fuzz/fuzz_save"

rm -rf "$OUT/seeds"
mkdir -p "$OUT/seeds" "$OUT/corpus"
cd "$PROJ"
FUZZ_SEEDS_OUT="$OUT/seeds" "$BIN" > "$OUT/seeds.log" 2>&1 || {
    echo "✗ семена не записались:"; tail -10 "$OUT/seeds.log" | sed 's/^/    /'; exit 1; }

echo "==> Фаззинг: $SECONDS_TO_RUN с, $(ls "$OUT/seeds" | wc -l) семян, корпус $(ls "$OUT/corpus" | wc -l)"
# Память — с запасом на ASan; вход — до 256 КБ (выгрузка мира с
# регионами больше части); зависание дольше 10 с — тоже находка.
"$BIN" "$OUT/corpus" "$OUT/seeds" -max_total_time="$SECONDS_TO_RUN" \
    -rss_limit_mb=2048 -max_len=262144 -timeout=10 \
    -artifact_prefix="$OUT/" -print_final_stats=1 > "$OUT/run.log" 2>&1
code=$?
RUNS=$(grep -oE "stat::number_of_executed_units: [0-9]+" "$OUT/run.log" | grep -oE "[0-9]+$")
if [ "$code" -ne 0 ]; then
    echo "✗ фаззинг нашёл (код $code):"
    grep -E "^SUMMARY|ERROR:|runtime error" "$OUT/run.log" | head -5 | sed 's/^/    /'
    grep -oE "Test unit written to .*" "$OUT/run.log" | sed 's/^/    /'
    exit 1
fi
echo "✓ фаззинг: прогонов ${RUNS:-?}, находок нет; корпус — $(ls "$OUT/corpus" | wc -l) входов"
