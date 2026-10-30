#!/usr/bin/env python3
"""Сбор находок из отчётов направлений в черновой индекс реестра.

    python3 -I agents/_build_register.py [--md] [--counts]

Читает agents/<ID>.md (кроме файлов на «_»), находит заголовки
находок «### PREFIX-NNN · заголовок» и строку полей под ними
(01-SCOPE-AND-METHOD.md, §5). Печатает по умолчанию TSV: id, критичность,
категория, доказанность, отчёт, заголовок. --md — таблица Markdown,
отсортированная по критичности; --counts — счёт по отчётам и S1–S4.
Находки с «снято» в заголовке или в первых строках идут отдельно.
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
HEAD = re.compile(r"^###\s+([A-Z][A-Z0-9]*(?:-[A-Z0-9]+)*-\d{2,4})\s*[·:—-]\s*(.+?)\s*$")
FIELD = {
    "sev": re.compile(r"Критичность:\*{0,2}\s*(S[1-4])"),
    # re.M: поле последним в строке — «$» у конца строки, а не окна
    "cat": re.compile(r"Категория:\*{0,2}\s*([^·*\n]+?)\s*(?:·|$|\*)", re.M),
    "ev": re.compile(r"Доказанность:\*{0,2}\s*([^·*\n]+?)\s*(?:·|$|\*)", re.M),
}


def parse(path):
    out = []
    lines = open(path, encoding="utf-8").read().splitlines()
    for i, ln in enumerate(lines):
        m = HEAD.match(ln)
        if not m:
            continue
        rec = {"id": m.group(1), "title": m.group(2), "file": os.path.basename(path),
               "sev": "?", "cat": "?", "ev": "?", "withdrawn": "снято" in ln.lower()}
        window = "\n".join(lines[i + 1:i + 6])
        for k, rx in FIELD.items():
            f = rx.search(window)
            if f:
                rec[k] = f.group(1).strip()
        if re.search(r"(?im)^\s*-?\s*\**снято", window):
            rec["withdrawn"] = True
        out.append(rec)
    return out


def main():
    recs = []
    for name in sorted(os.listdir(HERE)):
        if name.endswith(".md") and not name.startswith("_"):
            # VER-* и REVIEW разбирают чужие находки: их заголовки — те же
            # ID, и в счёте они были бы двойным счётом.
            if name.startswith(("VER-", "REVIEW")):
                continue
            recs += parse(os.path.join(HERE, name))
    order = {"S1": 1, "S2": 2, "S3": 3, "S4": 4}
    recs.sort(key=lambda r: (r["withdrawn"], order.get(r["sev"], 9), r["id"]))
    if "--counts" in sys.argv:
        by = {}
        for r in recs:
            if r["withdrawn"]:
                continue
            c = by.setdefault(r["file"], {"S1": 0, "S2": 0, "S3": 0, "S4": 0, "?": 0})
            c[r["sev"] if r["sev"] in c else "?"] += 1
        tot = {"S1": 0, "S2": 0, "S3": 0, "S4": 0, "?": 0}
        for f, c in by.items():
            print(f"{f}\t" + "\t".join(f"{k}={v}" for k, v in c.items()))
            for k in tot:
                tot[k] += c[k]
        print("ИТОГО\t" + "\t".join(f"{k}={v}" for k, v in tot.items()))
        return
    if "--md" in sys.argv:
        print("| ID | крит. | кат. | доказанность | отчёт | заголовок |")
        print("|---|---|---|---|---|---|")
        for r in recs:
            t = r["title"].replace("|", "\\|")
            if r["withdrawn"]:
                t = "~~" + t + "~~ (снято)"
            print(f"| {r['id']} | {r['sev']} | {r['cat']} | {r['ev']} | `agents/{r['file']}` | {t} |")
        return
    for r in recs:
        print("\t".join([r["id"], r["sev"], r["cat"], r["ev"], r["file"], r["title"],
                         "снято" if r["withdrawn"] else ""]))


if __name__ == "__main__":
    main()
