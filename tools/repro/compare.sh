#!/usr/bin/env bash
# Воспроизводимость сборок (аудит ИБ, 3.5; TODO «Воспроизводимость
# сборок — сравнить байты»): одна ревизия — одни байты. Собирает дважды
# с чистого листа и сравнивает: Windows — Galdhold.exe и архив, APK —
# файл, а разошлись — записи архива, которые разошлись.
#
#   tools/repro/compare.sh [windows|apk|all]
#
# Сборки — те же, что для скачивания (docs/PROCESS.md, «Сборки для
# скачивания»): tools/windows/build.sh и ./build_gradle.sh debug. Для
# APK нужен Android SDK (ANDROID_HOME или sdk.dir) и glslc в PATH.
# Итог — в build/repro/, код возврата 0 — байты совпали. Пока идёт
# сравнение, исходники не править: сборки берут рабочее дерево, и
# правка между ними — расхождение не сборки, а исходника (надёжнее —
# в отдельном `git worktree` нужной ревизии).
set -u
PROJ="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="$PROJ/build/repro"
WHAT="${1:-all}"
mkdir -p "$OUT"
fail=0

sha() { sha256sum "$1" | cut -d' ' -f1; }

same() {   # имя, файл 1, файл 2
    local a b
    a="$(sha "$2")"; b="$(sha "$3")"
    if [ "$a" = "$b" ]; then
        echo "✓ $1: байты совпали ($a)"
    else
        echo "✗ $1: байты разошлись ($a / $b)"
        fail=1
    fi
}

# Записи двух архивов, которые разошлись, — по CRC и размеру.
zipdiff() {
    python3 -I - "$1" "$2" <<'PY'
import sys, zipfile
a, b = (zipfile.ZipFile(p) for p in sys.argv[1:3])
ia = {i.filename: (i.CRC, i.file_size, i.date_time) for i in a.infolist()}
ib = {i.filename: (i.CRC, i.file_size, i.date_time) for i in b.infolist()}
for n in sorted(set(ia) | set(ib)):
    if ia.get(n) != ib.get(n):
        print("    разошлось:", n, ia.get(n), ib.get(n))
PY
}

if [ "$WHAT" = windows ] || [ "$WHAT" = all ]; then
    for i in 1 2; do
        rm -rf "$PROJ/build/windows"
        echo "==> Windows, сборка $i..."
        "$PROJ/tools/windows/build.sh" > "$OUT/windows-$i.log" 2>&1 || {
            echo "✗ Windows: сборка $i не прошла — $OUT/windows-$i.log"; exit 1; }
        cp "$PROJ/build/windows/Galdhold/Galdhold.exe" "$OUT/Galdhold-$i.exe"
        cp "$PROJ/build/windows/Galdhold-windows.zip" "$OUT/Galdhold-windows-$i.zip"
    done
    same "Windows, Galdhold.exe" "$OUT/Galdhold-1.exe" "$OUT/Galdhold-2.exe"
    same "Windows, архив" "$OUT/Galdhold-windows-1.zip" "$OUT/Galdhold-windows-2.zip"
    cmp -s "$OUT/Galdhold-windows-1.zip" "$OUT/Galdhold-windows-2.zip" ||
        zipdiff "$OUT/Galdhold-windows-1.zip" "$OUT/Galdhold-windows-2.zip"
fi

if [ "$WHAT" = apk ] || [ "$WHAT" = all ]; then
    for i in 1 2; do
        rm -rf "$PROJ/app/build" "$PROJ/app/.cxx"
        echo "==> APK, сборка $i..."
        ( cd "$PROJ" && ./build_gradle.sh debug ) > "$OUT/apk-$i.log" 2>&1 || {
            echo "✗ APK: сборка $i не прошла — $OUT/apk-$i.log"; exit 1; }
        cp "$PROJ/app/build/outputs/apk/debug/app-debug.apk" "$OUT/app-debug-$i.apk"
    done
    same "APK" "$OUT/app-debug-1.apk" "$OUT/app-debug-2.apk"
    cmp -s "$OUT/app-debug-1.apk" "$OUT/app-debug-2.apk" ||
        zipdiff "$OUT/app-debug-1.apk" "$OUT/app-debug-2.apk"
fi
exit "$fail"
