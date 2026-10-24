#!/usr/bin/env python3
"""История Git на секреты, адреса авторов и большие файлы — локально.

    python3 tools/security/history_scan.py [--fetch] [--big МиБ] [--top N]

Аудит информационной безопасности, раздел 3.3
(`ROADMAP/Аудит информационной безопасности.md`): `security.secrets` DP
Verify смотрит текущие файлы, а удалённое в прошлых коммитах — нет.
Здесь — каждый объект, достижимый из любой ссылки: ветки, удалённые
ветки, теги и головы PR (`--fetch` забирает `refs/pull/*/head` и теги в
`refs/audit/…` этого клона, ничего не отправляя). Шаблоны секретов —
те же, что у DP Verify (`dpverify/checks/secrets.py`): один источник.

Значение секрета не печатается — только первые 4 символа (как F-24 DP
Verify). Адреса в метаданных коммитов печатаются замаскированными:
отчёт ложится в репозиторий (`docs/audits/SECURITY_AUDIT.md`), а
личным адресам там не место.

Код возврата: 1 — найден секрет или файл ключа, 0 — нет. Большие файлы
и адреса — сведения для отчёта, а не провал.
"""
import argparse
import collections
import os
import re
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "dpv"))
from dpverify.checks.secrets import COMBINED, KEY_FILE, NAMES, masked  # noqa: E402

RASTER = {".png", ".jpg", ".jpeg", ".gif", ".webp", ".bmp", ".ico", ".tga", ".psd"}
BUILT = {".apk", ".aab", ".so", ".exe", ".dll", ".zip", ".7z", ".tar", ".gz", ".jar", ".dex", ".a", ".o"}
NOREPLY = re.compile(r"(?:^|[.@])(?:users\.)?noreply\.github\.com$|^noreply@|@anthropic\.com$", re.I)


def git(*args, data=None):
    return subprocess.run(["git", *args], cwd=ROOT, input=data, capture_output=True, check=True).stdout


def fetch_all():
    """Головы PR и теги — в refs/audit/ этого клона; из истории ничего не уходит."""
    subprocess.run(["git", "fetch", "-q", "origin", "+refs/pull/*/head:refs/audit/pull/*",
                    "+refs/tags/*:refs/audit/tags/*"], cwd=ROOT, check=False)


def blobs():
    """Каждый объект-файл всех ссылок: id → (путь, размер)."""
    paths = {}
    for line in git("rev-list", "--objects", "--all").decode("utf-8", "replace").splitlines():
        sha, _, path = line.partition(" ")
        if path and sha not in paths:
            paths[sha] = path
    out = {}
    check = git("cat-file", "--batch-check=%(objectname) %(objecttype) %(objectsize)",
                data="\n".join(paths).encode()).decode().splitlines()
    for line in check:
        parts = line.split()
        if len(parts) < 3:   # «<id> missing»: объекта в клоне нет
            continue
        sha, kind, size = parts
        if kind == "blob":
            out[sha] = (paths[sha], int(size))
    return out


def read_blobs(shas):
    """Содержимое объектов одним `git cat-file --batch`: по одному id —
    и сразу его ответ. Все id разом заполнили бы канал вывода раньше,
    чем git дочитал бы ввод, — и оба встали бы."""
    proc = subprocess.Popen(["git", "cat-file", "--batch"], cwd=ROOT, stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE)
    for sha in shas:
        proc.stdin.write(sha.encode() + b"\n")
        proc.stdin.flush()
        head = proc.stdout.readline().split()
        if len(head) < 3:   # «<id> missing»: объекта в клоне нет
            continue
        size = int(head[2])
        body = proc.stdout.read(size)
        proc.stdout.read(1)
        yield head[0].decode(), body
    proc.stdin.close()
    proc.wait()


def first_commit(sha):
    """Коммит, где объект появился впервые, — только для находок: дорого."""
    out = git("log", "--all", "--reverse", "--format=%h %ad", "--date=short", f"--find-object={sha}")
    lines = out.decode().splitlines()
    return lines[0] if lines else "?"


def scan_text(text, where, findings):
    for n, line in enumerate(text.splitlines(), 1):
        for m in COMBINED.finditer(line):
            rule, what = NAMES[m.lastgroup]
            findings.append((rule, f"{what} ({masked(m.group(0))})", where, n))


def mask_address(addr):
    """«a…@domain» — тип адреса виден, сам адрес — нет."""
    if NOREPLY.search(addr):
        return addr if addr.lower().endswith(("noreply.github.com", "anthropic.com")) and "+" not in addr \
            else "…@" + addr.split("@")[-1]
    user, _, domain = addr.partition("@")
    return (user[:1] + "…@" + domain) if domain else "(пусто)"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--fetch", action="store_true", help="забрать головы PR и теги в refs/audit/")
    ap.add_argument("--big", type=float, default=1.0, help="большой файл — от стольких МиБ (1)")
    ap.add_argument("--top", type=int, default=15, help="сколько больших файлов назвать (15)")
    args = ap.parse_args()
    if args.fetch:
        fetch_all()

    refs = git("for-each-ref", "--format=%(refname)").decode().split()
    commits = git("rev-list", "--all").decode().split()
    shallow = os.path.exists(os.path.join(ROOT, ".git", "shallow"))
    allblobs = blobs()
    tags = {r.rsplit("/tags/", 1)[1] for r in refs if "/tags/" in r}
    print(f"ссылок {len(refs)} (голов PR — {sum(r.startswith('refs/audit/pull/') for r in refs)}, "
          f"тегов — {len(tags)}), коммитов {len(commits)}, файлов-объектов "
          f"{len(allblobs)}" + ("; клон с .git/shallow — проверьте, что граница не в своей истории"
                                if shallow else ""))

    # ---- Секреты: файлы всех ссылок, сообщения коммитов и тегов ----
    findings = []
    for sha, (path, _) in allblobs.items():
        if KEY_FILE.search(path):
            findings.append(("key-file", "файл ключа или хранилища", f"{path} [{sha[:10]}]", 0))
    for sha, body in read_blobs(list(allblobs)):
        if b"\0" in body[:8000]:
            continue
        scan_text(body.decode("utf-8", "replace"), f"{allblobs[sha][0]} [{sha[:10]}]", findings)
    messages = git("log", "--all", "--format=%H%x00%B%x01").decode("utf-8", "replace")
    for chunk in messages.split("\x01"):
        sha, _, body = chunk.strip("\n").partition("\0")
        if sha:
            scan_text(body, f"сообщение {sha[:10]}", findings)
    # Аннотированные теги — своё сообщение и свой создатель.
    tagged = git("for-each-ref", "--format=%(refname)%00%(contents)%01", "refs/tags", "refs/audit/tags")
    for chunk in tagged.decode("utf-8", "replace").split("\x01"):
        ref, _, body = chunk.strip("\n").partition("\0")
        if ref and body:
            scan_text(body, f"тег {ref}", findings)
    print(f"\nСекреты и файлы ключей: {len(findings)}")
    for rule, what, where, line in findings:
        blob = re.search(r"\[([0-9a-f]{10})\]", where)
        since = first_commit(blob.group(1)) if blob else ""
        print(f"  {rule}: {what} — {where}" + (f":{line}" if line else "") + (f", с {since}" if since else ""))

    # ---- Адреса и имена в метаданных коммитов ----
    people = collections.Counter()
    log = git("log", "--all", "--format=%an\t%ae%n%cn\t%ce").decode("utf-8", "replace").splitlines()
    log += git("for-each-ref", "--format=%(taggername)\t%(taggeremail:trim)", "refs/tags",
               "refs/audit/tags").decode("utf-8", "replace").splitlines()
    for line in log:
        if not line.strip():
            continue  # лёгкий тег — создателя нет
        name, _, addr = line.partition("\t")
        people[(name, mask_address(addr), bool(NOREPLY.search(addr)))] += 1
    print(f"\nАвторы и коммитеры (адрес замаскирован; noreply — служебный): {len(people)}")
    for (name, addr, noreply), n in people.most_common():
        print(f"  {n:5d}  {name} <{addr}>{'  noreply' if noreply else ''}")

    # ---- Большие и двоичные файлы ----
    limit = int(args.big * 1024 * 1024)
    kinds = collections.defaultdict(lambda: [0, 0])
    for path, size in allblobs.values():
        ext = os.path.splitext(path)[1].lower()
        if ext in RASTER or ext in BUILT:
            kinds[ext][0] += 1
            kinds[ext][1] += size
    # Строка rev-list --objects — «id» или «id путь», а путь бывает с
    # пробелами: id — первое слово строки.
    main_objects = {line.split(" ", 1)[0] for line in
                    git("rev-list", "--objects", "origin/main").decode("utf-8", "replace").splitlines()} \
        if "refs/remotes/origin/main" in refs else set()
    big = sorted(((size, path, sha) for sha, (path, size) in allblobs.items() if size >= limit), reverse=True)
    print(f"\nДвоичное по типам (растр и сборки): {len(kinds)} типов")
    for ext, (n, size) in sorted(kinds.items(), key=lambda kv: -kv[1][1]):
        print(f"  {ext:6s} {n:5d} шт., {size / 1048576:8.1f} МиБ")
    print(f"\nФайлы от {args.big:g} МиБ: {len(big)}; самые большие:")
    for size, path, sha in big[:args.top]:
        print(f"  {size / 1048576:7.1f} МиБ  {path}" + ("  (в истории main)" if sha in main_objects else ""))
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
