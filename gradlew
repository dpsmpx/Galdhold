#!/bin/sh
# ============================================================
# Gradle wrapper. Скачивает дистрибутив, указанный в
# gradle/wrapper/gradle-wrapper.properties, и запускает сборку.
#
# gradle-wrapper.jar в репозиторий не коммитится (бинарник), вместо
# него дистрибутив скачивается напрямую — так же, как это делает
# сам wrapper, только без промежуточного jar.
#
# Скачанное сверяется с distributionSha256Sum из того же файла, как
# у штатного wrapper: подменённый дистрибутив — это подменённая сборка
# (аудит ИБ, раздел 3.4). Хэш не сошёлся — архив удаляется, сборки нет;
# хэша в файле нет — предупреждение: сверять не с чем.
# ============================================================
set -e

DIR="$(cd "$(dirname "$0")" && pwd)"
PROPS="$DIR/gradle/wrapper/gradle-wrapper.properties"

if [ ! -f "$PROPS" ]; then
    echo "gradlew: не найден $PROPS" >&2
    exit 1
fi

# Если gradle-wrapper.jar на месте — используем штатный путь.
if [ -f "$DIR/gradle/wrapper/gradle-wrapper.jar" ]; then
    exec java -classpath "$DIR/gradle/wrapper/gradle-wrapper.jar" \
        org.gradle.wrapper.GradleWrapperMain "$@"
fi

DIST_URL=$(sed -n 's/^distributionUrl=//p' "$PROPS" | sed 's|\\:|:|g')
DIST_SHA=$(sed -n 's/^distributionSha256Sum=//p' "$PROPS" | tr -d '[:space:]' | tr 'A-F' 'a-f')
VERSION=$(echo "$DIST_URL" | sed -n 's|.*/gradle-\([0-9.]*\)-.*|\1|p')
HOME_DIR="${GRADLE_USER_HOME:-$HOME/.gradle}"
TARGET="$HOME_DIR/wrapper/dists/gradle-$VERSION"

if [ ! -x "$TARGET/bin/gradle" ]; then
    echo "==> Скачиваю Gradle $VERSION..."
    mkdir -p "$TARGET"
    TMP="$TARGET/gradle.zip"
    if command -v curl >/dev/null 2>&1; then
        curl -fSL -o "$TMP" "$DIST_URL"
    elif command -v wget >/dev/null 2>&1; then
        wget -O "$TMP" "$DIST_URL"
    else
        echo "gradlew: нужен curl или wget" >&2
        exit 1
    fi
    if [ -n "$DIST_SHA" ]; then
        if command -v sha256sum >/dev/null 2>&1; then
            GOT=$(sha256sum "$TMP" | cut -d' ' -f1)
        elif command -v shasum >/dev/null 2>&1; then
            GOT=$(shasum -a 256 "$TMP" | cut -d' ' -f1)
        else
            echo "gradlew: нечем сверить хэш дистрибутива — нужен sha256sum или shasum" >&2
            rm -rf "$TARGET"
            exit 1
        fi
        if [ "$GOT" != "$DIST_SHA" ]; then
            echo "gradlew: хэш дистрибутива не сошёлся с distributionSha256Sum — архив удалён" >&2
            echo "  ждали $DIST_SHA" >&2
            echo "  пришёл $GOT" >&2
            rm -rf "$TARGET"
            exit 1
        fi
    else
        echo "gradlew: ! в gradle-wrapper.properties нет distributionSha256Sum — дистрибутив не сверен" >&2
    fi
    unzip -q -o "$TMP" -d "$TARGET.tmp"
    mv "$TARGET.tmp/gradle-$VERSION"/* "$TARGET/"
    rm -rf "$TARGET.tmp" "$TMP"
fi

exec "$TARGET/bin/gradle" "$@"
