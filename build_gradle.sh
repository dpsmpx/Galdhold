#!/data/data/com.termux/files/usr/bin/bash
# ============================================================
# VoxelRPG: сборка APK через gradle (альтернативный путь).
#
# Используется, когда установлен Android SDK с gradle wrapper.
# Требования: gradlew в корне проекта.
#
#   ./build_gradle.sh [debug|release] [install]  — APK игры
#   ./build_gradle.sh polygon [install]          — APK полигона движка
#                                                  (отладочный, код с -O2)
# ============================================================

set -e

PROJ="$(cd "$(dirname "$0")" && pwd)"
cd "$PROJ"

MODE="release"
INSTALL=0
for arg in "$@"; do
    case "$arg" in
        debug)   MODE="debug" ;;
        release) MODE="release" ;;
        polygon) MODE="polygon" ;;
        install) INSTALL=1 ;;
    esac
done

# ---- Проверка gradlew ----
if [ ! -f "./gradlew" ]; then
    echo "==> gradlew не найден — копирую из системного gradle..."

    if ! command -v gradle >/dev/null 2>&1; then
        echo "✗ gradle не найден"
        echo "  Установи: pkg install gradle"
        echo "  Или используй ./build.sh для ручной сборки APK."
        exit 1
    fi

    gradle wrapper --gradle-version 8.4
fi

chmod +x ./gradlew

# Задачи — с именем проекта: без него gradle собрал бы оба APK сразу.
if [ "$MODE" = "polygon" ]; then
    ./gradlew :polygon:assembleDebug
    APK=$(find polygon/android/build/outputs/apk/debug -name "*.apk" | head -1)
elif [ "$MODE" = "debug" ]; then
    ./gradlew :app:assembleDebug
    APK=$(find app/build/outputs/apk/debug -name "*.apk" | head -1)
elif [ ! -f app/release.keystore ]; then
    # Релиз подписывается только своим ключом (app/build.gradle); без
    # него — отладочная сборка, а не релиз с чужой подписью.
    echo "==> app/release.keystore нет — собираю отладочный APK (для своего телефона)."
    ./gradlew :app:assembleDebug
    APK=$(find app/build/outputs/apk/debug -name "*.apk" | head -1)
else
    ./gradlew :app:assembleRelease
    APK=$(find app/build/outputs/apk/release -name "*.apk" | head -1)
fi

if [ -z "$APK" ]; then
    echo "✗ APK не найден"
    exit 1
fi

echo ""
echo "✓ APK готов: $APK"
echo "  Размер: $(du -h "$APK" | cut -f1)"
echo ""

if [ "$INSTALL" -eq 1 ]; then
    adb install -r "$APK"
fi