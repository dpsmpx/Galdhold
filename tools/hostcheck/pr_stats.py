#!/usr/bin/env python3
"""Замер по истории PR: переделки до и после даты (ROADMAP 3.1.2, итог).

    python3 tools/hostcheck/pr_stats.py [--split ГГГГ-ММ-ДД] [--ref origin/main]

Граница по умолчанию — 4 октября 2026: вечером 3-го заработали
инструменты процесса (PR #158: affected.py, brief.py, scope_check.py).

Каждый PR, влитый в main коммитом слияния (первый родитель — main,
в теме — «#N»): его коммиты (от main до второго родителя), строки,
которые они правили один за другим (добавленные и удалённые по
коммитам), и строки итогового диффа слияния. Переделка — отношение
первого ко второму: 1,0 — каждая правленая строка дожила до вливания;
больше — правленое переписывалось или убиралось в том же PR (находки
проверяющего, красные прогоны, лишние правки). Двоичные файлы и
README.md (его переписывают скрипты) не считаются.

Нужна полная история (git fetch --unshallow): в неглубоком клоне
начало истории обрезано.
"""
import re
import statistics
import subprocess
import sys

SKIP = {"README.md"}


def git(*args):
    return subprocess.run(["git", "-c", "core.quotePath=false", *args],
                          capture_output=True, text=True, check=False).stdout


def lines(numstat):
    total = 0
    for row in numstat.splitlines():
        parts = row.split("\t")
        if len(parts) != 3 or parts[0] == "-" or parts[2] in SKIP:
            continue
        total += int(parts[0]) + int(parts[1])
    return total


def prs(ref):
    out = []
    for row in git("log", "--first-parent", "--merges", "--format=%H %P|%ad|%s", "--date=short",
                   ref).splitlines():
        head, date, subject = row.split("|", 2)
        shas = head.split()
        m = re.search(r"#(\d+)", subject)
        if len(shas) < 3 or not m:
            continue
        merge, base, tip = shas[0], shas[1], shas[2]
        commits = git("rev-list", "--no-merges", f"{base}..{tip}").split()
        if not commits:
            continue
        churn = sum(lines(git("show", "--numstat", "--format=", c)) for c in commits)
        net = lines(git("diff", "--numstat", base, merge))
        if net == 0:
            continue
        out.append({"pr": int(m.group(1)), "date": date, "commits": len(commits),
                    "churn": churn, "net": net, "rework": churn / net})
    return out


def num(x):
    """Число с запятой, как в документах."""
    return f"{x:.2f}".replace(".", ",")


def summary(rows):
    if not rows:
        return "нет PR"
    rw = [r["rework"] for r in rows]
    cm = [r["commits"] for r in rows]
    heavy = sum(1 for x in rw if x >= 1.5)
    return (f"PR {len(rows)}: переделка — медиана {num(statistics.median(rw))}, "
            f"среднее {num(statistics.mean(rw))}; PR с переделкой ≥ 1,5 — {heavy} "
            f"({100 * heavy / len(rows):.0f}%); коммитов на PR — медиана {statistics.median(cm):.0f}")


# Группы по числу коммитов: крупный PR переделывается больше сам по себе,
# сравнивать до и после — внутри группы.
SIZES = [(1, 2), (3, 5), (6, 15), (16, None)]


def main():
    args = sys.argv[1:]
    split, ref = "2026-10-04", "origin/main"
    while args:
        if args[0] == "--split" and len(args) > 1:
            split, args = args[1], args[2:]
        elif args[0] == "--ref" and len(args) > 1:
            ref, args = args[1], args[2:]
        else:
            print(__doc__)
            return 2
    if git("rev-parse", "--is-shallow-repository").strip() == "true":
        print("pr_stats: клон неглубокий — сперва git fetch --unshallow")
        return 2
    if not git("rev-parse", "--verify", "--quiet", ref + "^{commit}").strip():
        print(f"pr_stats: {ref} не найден в Git")
        return 2
    rows = prs(ref)
    before = [r for r in rows if r["date"] < split]
    after = [r for r in rows if r["date"] >= split]
    print(f"до {split}: {summary(before)}")
    print(f"с {split}: {summary(after)}")
    for lo, hi in SIZES:
        fits = lambda r: r["commits"] >= lo and (hi is None or r["commits"] <= hi)
        b = [r["rework"] for r in before if fits(r)]
        a = [r["rework"] for r in after if fits(r)]
        size = f"{lo}–{hi}" if hi else f"{lo} и больше"
        med = lambda xs: num(statistics.median(xs)) if xs else "—"
        print(f"  коммитов {size}: медиана {med(b)} (PR {len(b)}) → {med(a)} (PR {len(a)})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
