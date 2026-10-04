#!/usr/bin/env bash
# ============================================================
# Метка времени на состояние репозитория — доказательство того, что
# код существовал к дате (docs/audits/PROTECTION_AUDIT.md, шаг 0.9).
#
#   tools/evidence/stamp.sh            — снимок по веткам origin
#   tools/evidence/stamp.sh --upgrade  — дополнить ожидающие метки
#                                        OpenTimestamps (через несколько
#                                        часов после снимка)
#
# Пишет docs/evidence/<дата>/:
#   manifest.txt      что зафиксировано: коммиты и деревья всех веток и
#                     меток, SHA-256 содержимого каждого корня;
#   manifest.txt.ots  OpenTimestamps — метка в блокчейне Bitcoin
#                     (сначала ожидающая, после --upgrade — полная);
#   manifest.tsq/.tsr запрос и ответ RFC 3161 службы FreeTSA, с её
#                     сертификатами tsa.crt и cacert.pem для проверки.
#
# Коммит Git — хэш всего дерева, поэтому метка на его хэш доказывает,
# что всё его содержимое было к дате. SHA-256 содержимого — на случай,
# если когда-нибудь понадобится не опираться на SHA-1.
#
# Проверка:
#   ots verify docs/evidence/<дата>/manifest.txt.ots
#   openssl ts -verify -in manifest.tsr -queryfile manifest.tsq \
#       -CAfile cacert.pem -untrusted tsa.crt
# ============================================================
set -euo pipefail
PROJ="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$PROJ"

if [ "${1:-}" = "--upgrade" ]; then
    for f in docs/evidence/*/manifest.txt.ots; do
        echo "==> $f"
        ots upgrade "$f" || true
    done
    exit 0
fi

command -v ots >/dev/null || { echo "нужен ots: pip install opentimestamps-client"; exit 1; }
command -v openssl >/dev/null || { echo "нужен openssl"; exit 1; }

[ "$(git rev-parse --is-shallow-repository)" = true ] && git fetch -q --unshallow origin
git fetch -q --tags origin

DAY="$(date -u +%Y-%m-%d)"
OUT="docs/evidence/$DAY"
mkdir -p "$OUT"
M="$OUT/manifest.txt"

# SHA-256 содержимого дерева: каждый файл — путь и SHA-256 его байтов,
# по порядку путей; хэш этого списка. Пересчитывается из любого клона.
content_sha256() {
    git ls-tree -r -z "$1" | while IFS= read -r -d '' line; do
        local meta="${line%%$'\t'*}" path="${line#*$'\t'}"
        local type="${meta#* }"; type="${type%% *}"
        [ "$type" = blob ] || continue
        local obj="${meta##* }"
        printf '%s  %s\n' "$(git cat-file blob "$obj" | sha256sum | cut -d' ' -f1)" "$path"
    done | sha256sum | cut -d' ' -f1
}

{
    echo "Galdhold — снимок репозитория для метки времени"
    echo "Репозиторий: https://github.com/dpsmpx/Galdhold (закрытый, DECISIONS.md Р12; прежнее имя — 3D_Voxel_OpenWorld_RPG)"
    echo "Правообладатель: dpsmpx"
    echo "Снимок сделан (UTC): $(date -u +%Y-%m-%dT%H:%M:%SZ)"
    echo "Коммитов в истории main: $(git rev-list --count origin/main)"
    echo "Первый коммит: $(git rev-list --max-parents=0 origin/main | tail -1)"
    echo
    echo "Ветки и метки: коммит / дерево / SHA-256 содержимого"
    git for-each-ref --format='%(refname:short) %(objectname)' refs/remotes/origin refs/tags \
        | grep -v ' refs/remotes/origin/HEAD' | sort | while read -r ref sha; do
        c="$(git rev-parse "$sha^{commit}")"
        t="$(git rev-parse "$c^{tree}")"
        echo "$ref  commit $c  tree $t  content-sha256 $(content_sha256 "$c")"
    done
} > "$M"
echo "==> $M — $(wc -l < "$M") строк"

# OpenTimestamps.
rm -f "$M.ots"
ots stamp "$M"

# RFC 3161 — FreeTSA.
openssl ts -query -data "$M" -no_nonce -sha512 -cert -out "$OUT/manifest.tsq"
curl -sSf -H "Content-Type: application/timestamp-query" \
    --data-binary "@$OUT/manifest.tsq" https://freetsa.org/tsr -o "$OUT/manifest.tsr"
curl -sSf https://freetsa.org/files/tsa.crt -o "$OUT/tsa.crt"
curl -sSf https://freetsa.org/files/cacert.pem -o "$OUT/cacert.pem"
openssl ts -verify -in "$OUT/manifest.tsr" -queryfile "$OUT/manifest.tsq" \
    -CAfile "$OUT/cacert.pem" -untrusted "$OUT/tsa.crt"
openssl ts -reply -in "$OUT/manifest.tsr" -text | grep -E 'Time stamp|Serial'

echo "✓ Метки: $OUT. Закоммитить; через несколько часов — tools/evidence/stamp.sh --upgrade."
