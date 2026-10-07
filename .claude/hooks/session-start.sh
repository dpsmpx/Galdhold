#!/bin/bash
# ============================================================
# Хук начала веб-сессии Claude Code: всё, что нужно
# tools/hostcheck/run.sh и polygon/run.sh --auto.
#
#   * пакеты — тот же список, что ставит CI (.github/workflows/
#     build.yml, задачи движка и windows): компилятор, cmake и ninja,
#     zlib, загрузчик Vulkan, lavapipe (кадры полигона без GPU), слой
#     проверки Vulkan, компилятор шейдеров, MinGW-w64 и Wine, qemu и
#     библиотеки ARM64;
#   * third_party (glm, EnTT, toml++, Vulkan-Headers, SDL3) — им же,
#     hostcheck --deps: список и версии живут в одном месте.
#
# Только в веб-сессии; повторный запуск ничего не ставит заново.
# ============================================================
set -euo pipefail

if [ "${CLAUDE_CODE_REMOTE:-}" != "true" ]; then
    exit 0
fi

PROJ="${CLAUDE_PROJECT_DIR:-$(cd "$(dirname "$0")/../.." && pwd)}"
# libclang-rt-dev — рантайм санитайзеров clang: без него hostcheck не
# слинкует проверки под ASan и UBSan (tools/hostcheck/sanitize.sh).
PKGS=(clang libclang-rt-dev cmake ninja-build zlib1g-dev libvulkan-dev
      mesa-vulkan-drivers vulkan-validationlayers glslang-tools)
# По желанию: lld, llvm, MinGW-w64 и Wine — сборка Windows и её
# проверка (tools/windows/build.sh, check.sh; CLAUDE.md требует их на
# правку core/, platform/, save/ и сборки); qemu-user и библиотеки
# ARM64 — цель arm64 у tools/worldhash: мир телефона против мира
# компьютера (DECISIONS Р2). Пакеты тяжёлые и привязаны к версии
# системы, поэтому их сбой хук не роняет: hostcheck пропускает эти шаги
# со словами, а невлитые ветки ниже печатаются всё равно.
OPT_PKGS=(lld llvm g++-mingw-w64-x86-64-posix wine64
          qemu-user libc6-arm64-cross libstdc++-13-dev-arm64-cross)

SUDO=""
[ "$(id -u)" -ne 0 ] && SUDO="sudo -n"
missing() { for p in "$@"; do dpkg -s "$p" >/dev/null 2>&1 || echo "$p"; done; }
APT_UPDATED=0
install() {   # install ПАКЕТ… — ставит недостающие; код apt
    [ "$APT_UPDATED" -eq 1 ] || { $SUDO apt-get update -qq; APT_UPDATED=1; }
    DEBIAN_FRONTEND=noninteractive $SUDO apt-get install -y -qq "$@" >/dev/null
}

mapfile -t MISSING < <(missing "${PKGS[@]}")
if [ "${#MISSING[@]}" -gt 0 ]; then
    echo "session-start: ставлю ${MISSING[*]}"
    install "${MISSING[@]}"
fi
mapfile -t MISSING < <(missing "${OPT_PKGS[@]}")
if [ "${#MISSING[@]}" -gt 0 ]; then
    echo "session-start: ставлю по желанию ${MISSING[*]}"
    install "${MISSING[@]}" ||
        echo "session-start: ! не поставились ${MISSING[*]} — Windows и цель arm64 у worldhash hostcheck пропустит"
fi

"$PROJ/tools/hostcheck/run.sh" --deps

# ---- Невлитая работа прошлых сессий ----
#
# Сессию обрывает лимит, и сделанное живёт только в запушенных ветках
# (CLAUDE.md, «Не терять работу между сессиями»). Здесь — ветки с
# коммитами, которых нет в main, свежие первыми: с них продолжают, а не
# делают заново.
{
    git -C "$PROJ" fetch -q origin 2>/dev/null || true
    echo "session-start: ветки с работой, не влитой в main (свежие первыми):"
    # Восемь самых свежих СРЕДИ невлитых: срез до отбора терял старую
    # ветку с невлитым коммитом за восемью свежими влитыми.
    found=0
    while read -r ref; do
        n="$(git -C "$PROJ" rev-list --count "origin/main..$ref" 2>/dev/null || echo 0)"
        [ "$n" -gt 0 ] || continue
        note=""
        git -C "$PROJ" merge-base origin/main "$ref" >/dev/null 2>&1 ||
            note=" (история не связана с main)"
        echo "  ${ref#origin/}: коммитов $n$note, последний — $(git -C "$PROJ" log -1 --format='%cr: %s' "$ref")"
        found=$((found + 1))
        [ "$found" -lt 8 ] || break
    done < <(git -C "$PROJ" for-each-ref --sort=-committerdate --format='%(refname:short)' \
                 refs/remotes/origin | grep -v -e '^origin$' -e '^origin/HEAD$' -e '^origin/main$')
    [ "$found" -gt 0 ] || echo "  нет"
    echo "  Перед работой сверить с ними задачу: git log origin/main..origin/<ветка>."
} || true
