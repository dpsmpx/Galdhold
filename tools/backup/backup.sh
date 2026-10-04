#!/usr/bin/env bash
# ============================================================
# Резервная копия проекта вне GitHub (docs/audits/PROTECTION_AUDIT.md,
# шаг 0.4). Репозиторий закрыт (DECISIONS.md, Р12) и живёт на одном
# аккаунте: потеря аккаунта, удаление или порча истории не должны
# стоить проекта.
#
#   tools/backup/backup.sh [каталог]     — по умолчанию ~/galdhold-backups
#
# Делает в каталоге <каталог>/<дата-время>/:
#   galdhold.bundle       вся история: все ветки и метки (git bundle);
#   SHA256SUMS            хэши файлов копии;
#   releases/             файлы релизов (если есть gh и вход в GitHub);
#   issues.json, pulls.json — список задач и запросов (если есть gh).
#
# Восстановление: git clone <каталог>/<дата-время>/galdhold.bundle Galdhold
#
# Копию — офлайн и ещё в одно место, не на тот же аккаунт: внешний диск,
# флешка, другое облако. Раз в неделю и перед крупными шагами.
# ============================================================
set -euo pipefail
PROJ="$(cd "$(dirname "$0")/../.." && pwd)"
ROOT="${1:-$HOME/galdhold-backups}"
OUT="$ROOT/$(date -u +%Y-%m-%d_%H%M)"
mkdir -p "$OUT"
cd "$PROJ"

echo "==> История с GitHub..."
[ "$(git rev-parse --is-shallow-repository)" = true ] && git fetch -q --unshallow origin
git fetch -q --prune --tags origin '+refs/heads/*:refs/remotes/origin/*'

# В копию — все ветки origin и все метки под их настоящими именами:
# ветки origin переносятся во временное голое хранилище как свои ветки,
# чтобы git clone из копии дал их как обычные ветки.
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
git init -q --bare "$TMP/repo.git"
git -C "$TMP/repo.git" fetch -q "$PROJ" '+refs/remotes/origin/*:refs/heads/*' '+refs/tags/*:refs/tags/*'
git -C "$TMP/repo.git" update-ref -d refs/heads/HEAD 2>/dev/null || true
git -C "$TMP/repo.git" symbolic-ref HEAD refs/heads/main
git -C "$TMP/repo.git" bundle create "$OUT/galdhold.bundle" --all
git bundle verify -q "$OUT/galdhold.bundle"
echo "✓ galdhold.bundle: $(git -C "$TMP/repo.git" for-each-ref | wc -l) веток и меток"

# Имя на GitHub — у самого GitHub, а не вписанное: репозиторий уже
# переименовывали (3D_Voxel_OpenWorld_RPG -> Galdhold, Р20), старое имя
# только перенаправляет, и его могут занять. origin даёт исходное имя
# (URL GitHub или прокси — последние две части пути), gh — нынешнее.
REPO=""
if command -v gh >/dev/null 2>&1 && gh auth status >/dev/null 2>&1; then
    ORIGIN_REPO="$(git remote get-url origin | sed -E 's#\.git$##; s#.*[:/]([^/]+/[^/]+)$#\1#')"
    REPO="$(gh repo view "$ORIGIN_REPO" --json nameWithOwner --jq .nameWithOwner 2>/dev/null)" || REPO=""
    [ -n "$REPO" ] || echo "! gh не нашёл репозиторий $ORIGIN_REPO — релизы, задачи и запросы не сохранены"
fi
if [ -n "$REPO" ]; then
    echo "==> Релизы, задачи и запросы ($REPO)..."
    mkdir -p "$OUT/releases"
    for tag in $(gh release list -R "$REPO" --limit 100 --json tagName --jq '.[].tagName'); do
        gh release download "$tag" -R "$REPO" -D "$OUT/releases/$tag" --clobber || true
    done
    gh issue list -R "$REPO" --state all --limit 1000 --json number,title,state,createdAt,body \
        > "$OUT/issues.json" || true
    gh pr list -R "$REPO" --state all --limit 1000 \
        --json number,title,state,createdAt,mergedAt,headRefName,body > "$OUT/pulls.json" || true
elif ! command -v gh >/dev/null 2>&1 || ! gh auth status >/dev/null 2>&1; then
    echo "! gh не найден или нет входа — релизы, задачи и запросы не сохранены"
    echo "  (pkg install gh или https://cli.github.com, затем gh auth login)"
fi

( cd "$OUT" && find . -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS )
echo "✓ Копия: $OUT ($(du -sh "$OUT" | cut -f1))"
echo "  Перенести офлайн и ещё в одно место. Проверка: cd \"$OUT\" && sha256sum -c SHA256SUMS"
