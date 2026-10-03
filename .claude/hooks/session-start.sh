#!/bin/bash
# ============================================================
# Хук начала веб-сессии Claude Code: всё, что нужно
# tools/hostcheck/run.sh и polygon/run.sh --auto.
#
#   * пакеты — тот же список, что ставит CI (.github/workflows/
#     build.yml, задача движка): компилятор, cmake и ninja, zlib,
#     загрузчик Vulkan, lavapipe (кадры полигона без GPU), слой
#     проверки Vulkan и компилятор шейдеров;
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

MISSING=()
for p in "${PKGS[@]}"; do
    dpkg -s "$p" >/dev/null 2>&1 || MISSING+=("$p")
done
if [ "${#MISSING[@]}" -gt 0 ]; then
    SUDO=""
    [ "$(id -u)" -ne 0 ] && SUDO="sudo -n"
    echo "session-start: ставлю ${MISSING[*]}"
    $SUDO apt-get update -qq
    DEBIAN_FRONTEND=noninteractive $SUDO apt-get install -y -qq "${MISSING[@]}" >/dev/null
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
    found=0
    while read -r ref; do
        n="$(git -C "$PROJ" rev-list --count "origin/main..$ref" 2>/dev/null || echo 0)"
        [ "$n" -gt 0 ] || continue
        found=1
        echo "  ${ref#origin/}: коммитов $n, последний — $(git -C "$PROJ" log -1 --format='%cr: %s' "$ref")"
    done < <(git -C "$PROJ" for-each-ref --sort=-committerdate --format='%(refname:short)' \
                 refs/remotes/origin | grep -v -e '^origin$' -e '^origin/HEAD$' -e '^origin/main$' | head -8)
    [ "$found" -eq 1 ] || echo "  нет"
    echo "  Перед работой сверить с ними задачу: git log origin/main..origin/<ветка>."
} || true
