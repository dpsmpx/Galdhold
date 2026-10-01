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
PKGS=(clang cmake ninja-build zlib1g-dev libvulkan-dev mesa-vulkan-drivers
      vulkan-validationlayers glslang-tools)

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
