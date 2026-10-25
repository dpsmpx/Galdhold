#!/usr/bin/env bash
# ============================================================
# deps.sh — сторонние зависимости в third_party/, закреплённые
# коммитами.
#
#   ./tools/deps.sh               — все
#   ./tools/deps.sh glm entt ...  — только названные
#
# Имена: glm, entt, tomlplusplus, Vulkan-Headers, SDL, zlib.
#
# Каждая берётся коммитом, а не меткой: метку можно переписать,
# коммит — нет. И каждый запуск сверяет уже скачанное: клон должен
# стоять на своём коммите без правок в отслеживаемых файлах, у EnTT
# (от него в third_party лежит один заголовок) — совпасть хэш
# заголовка. Не сошлось — скачивается заново. Раньше копия, раз
# скачанная по метке, больше не проверялась
# (docs/audits/PROJECT_AUDIT.md, № 23).
#
# Номер версии рядом с коммитом — для людей: уведомления о лицензиях
# (app/src/main/legal/THIRD_PARTY_NOTICES.txt) и docs/PROVENANCE.md
# называют версию. Новая версия — новый коммит здесь и там.
#
# Ошибку в зависимости, у которой нет исправленного выпуска, правит
# правка из tools/patches/: она ложится сразу после клона, и сверка
# тогда требует, чтобы отслеживаемые файлы отличались от коммита ровно
# ею. Вышел исправленный выпуск — новый коммит, правку удалить.
#
# Зовут: tools/hostcheck/hostcheck.sh (--deps — хук веб-сессии через run.sh), CI,
# tools/desktop/run.sh, tools/windows/build.sh.
# ============================================================
set -eu

PROJ="$(cd "$(dirname "$0")/.." && pwd)"
TP="${TP:-$PROJ/third_party}"

GLM_COMMIT=6f14f4792a0cde5d0cf2c910506724d61cb95834     # 1.1.0, метки нет
ENTT_COMMIT=78213075654a688e9da6bc49f7f873d25c26d12c    # v3.13.2
ENTT_SHA256=31be51708c7325ecb7877182fa9ee68a20fb2121ce6bcd6c1687506f0fb1c8b5
TOML_COMMIT=30172438cee64926dc41fdd9c11fb3ba5b2ba9de    # v3.4.0
VKH_COMMIT=577baa05033cf1d9236b3d078ca4b3269ed87a2b     # v1.3.280
SDL_COMMIT=fa2c02bb6e21974a89ea9824bc53c9932abe5f9c     # release-3.4.16
ZLIB_COMMIT=51b7f2abdade71cd9bb0e7a373ef2610ec6f9daf    # v1.3.1

# Отслеживаемые файлы клона $1 — ровно коммит и правка $2 (без правки —
# ровно коммит). Временный индекс ставится на коммит с правкой, и
# рабочие файлы сверяются с ним: любая другая правка, в тех же файлах
# или других, — расхождение. Индекс самого клона не трогается: сверка
# только читает, и параллельный запуск (hostcheck в фоне, сборка
# Windows) или забытый index.lock не выдаёт верный клон за испорченный.
as_pinned() {
    local dir="$1" patch="$2" tmp rc
    if [ -z "$patch" ]; then
        git -C "$dir" diff --quiet HEAD 2>/dev/null
        return
    fi
    tmp="$(mktemp -d)" || return 1
    GIT_INDEX_FILE="$tmp/index" git -C "$dir" read-tree HEAD 2>/dev/null &&
    GIT_INDEX_FILE="$tmp/index" git -C "$dir" apply --cached "$patch" 2>/dev/null &&
    GIT_INDEX_FILE="$tmp/index" git -C "$dir" diff --quiet 2>/dev/null
    rc=$?
    rm -rf "$tmp"
    return "$rc"
}

# Положить правку $2 на чистый клон $1 и сверить.
put_patch() {
    local dir="$1" patch="$2"
    echo "==> Правка $(basename "$dir"): $(basename "$patch")"
    { git -C "$dir" apply "$patch" && as_pinned "$dir" "$patch"; } || {
        echo "deps: правка $(basename "$patch") не легла на $(basename "$dir")"; exit 1; }
}

# Клон в $1 из $2 на коммите $3 с правкой $4 (необязательна). Уже стоит
# на нём и правлен ровно ею — остаётся как есть; стоит на нём чистым, а
# правка новая, — она ложится без нового клона.
pinned() {
    local dir="$1" url="$2" commit="$3" patch="${4:-}" name
    name="$(basename "$dir")"
    if [ "$(git -C "$dir" rev-parse HEAD 2>/dev/null)" = "$commit" ]; then
        as_pinned "$dir" "$patch" && return 0
        if [ -n "$patch" ] && git -C "$dir" diff --quiet HEAD 2>/dev/null; then
            put_patch "$dir" "$patch"
            return 0
        fi
    fi
    echo "==> Получаю $name $commit..."
    rm -rf "$dir" && mkdir -p "$dir"
    { git -C "$dir" init -q &&
      git -C "$dir" fetch -q --depth=1 "$url" "$commit" &&
      git -C "$dir" -c advice.detachedHead=false checkout -q FETCH_HEAD; } || {
        echo "deps: не удалось получить $name"; exit 1; }
    if [ -n "$patch" ]; then
        put_patch "$dir" "$patch"
    fi
}

entt_ok() {
    [ -f "$TP/entt/LICENSE" ] &&
    [ "$(sha256sum "$TP/entt/include/entt/entt.hpp" 2>/dev/null | cut -d' ' -f1)" = "$ENTT_SHA256" ]
}

# EnTT — один заголовок single_include и лицензия: MIT требует
# уведомления, файл лицензии не теряется.
entt() {
    entt_ok && return 0
    local src="$TP/entt-src"
    pinned "$src" https://github.com/skypjack/entt.git "$ENTT_COMMIT"
    rm -rf "$TP/entt"
    mkdir -p "$TP/entt/include/entt"
    cp "$src/single_include/entt/entt.hpp" "$TP/entt/include/entt/"
    cp "$src/LICENSE" "$TP/entt/LICENSE"
    rm -rf "$src"
    entt_ok || { echo "deps: заголовок EnTT не совпал с закреплённым хэшем"; exit 1; }
}

get() {
    case "$1" in
        glm)            pinned "$TP/glm" https://github.com/g-truc/glm.git "$GLM_COMMIT" ;;
        entt)           entt ;;
        # toml++ — разбор файлов контента (решение Р11). Заголовочная,
        # MIT; собирается в одной единице трансляции (src/data/toml.cpp).
        # Правка — три случая неопределённого поведения разбора (в ней
        # же — подробно).
        tomlplusplus)   pinned "$TP/tomlplusplus" https://github.com/marzer/tomlplusplus.git "$TOML_COMMIT" \
                               "$PROJ/tools/patches/tomlplusplus-3.4.0.patch" ;;
        Vulkan-Headers) pinned "$TP/Vulkan-Headers" https://github.com/KhronosGroup/Vulkan-Headers.git "$VKH_COMMIT" ;;
        # SDL3 — платформа компьютера (tools/desktop, tools/windows).
        SDL)            pinned "$TP/SDL" https://github.com/libsdl-org/SDL.git "$SDL_COMMIT" ;;
        # zlib — только сборке Windows: на Android и Linux она системная.
        zlib)           pinned "$TP/zlib" https://github.com/madler/zlib.git "$ZLIB_COMMIT" ;;
        *) echo "deps: неизвестная зависимость $1 (есть glm, entt, tomlplusplus, Vulkan-Headers, SDL, zlib)"; exit 2 ;;
    esac
}

mkdir -p "$TP"
if [ "$#" -eq 0 ]; then
    set -- glm entt tomlplusplus Vulkan-Headers SDL zlib
fi
for dep in "$@"; do get "$dep"; done
