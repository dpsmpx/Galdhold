#!/usr/bin/env python3
"""Границы задачи: изменённые с начала задачи файлы против разрешённых путей.

    python3 tools/hostcheck/scope_check.py start [--from SHA] "<задача>" <путь>…
        — начало задачи: запомнить HEAD (или SHA, если задача начата
          раньше, в том числе прошлой сессией) и разрешённые пути
          (build/task-scope.txt, только в этом контейнере)
    python3 tools/hostcheck/scope_check.py
        — проверить: что изменено с начала задачи и не входит в пути
    python3 tools/hostcheck/scope_check.py --since SHA <путь>…
        — то же без записи: начало и пути — из аргументов

Путь — файл, каталог (с «/» на конце) или шаблон (`*`, `?`, `[…]`).
Изменённое — коммиты от начала задачи, правки рабочего дерева и новые
файлы. Без записи всегда разрешены `TODO.md`, `ROADMAP/ROADMAP.md`
(отметка шага) и блок готовности в `README.md` (check_progress.py
--write): их меняет почти каждая задача (CLAUDE.md, «Работа над
задачей»).

Это первая фаза шага 3 «Процесса работы ИИ-агента» (ROADMAP): проверка
только находит и ничего не запрещает. Посторонний файл — убрать,
объяснить в PR или спросить автора. Блокирующий хук PreToolUse — после
статистики ложных срабатываний: что нашла проверка и было ли это
лишним, записывается в PR («сделано / осталось»).

Код возврата: 0 — всё в границах, 1 — есть посторонние, 2 — границы не
заданы или ошибка.
"""
import fnmatch
import os
import re
import subprocess
import sys

PROJ = os.path.realpath(os.path.join(os.path.dirname(__file__), "..", ".."))
SCOPE = os.path.join(PROJ, "build", "task-scope.txt")
ALWAYS = ["TODO.md", "ROADMAP/ROADMAP.md"]
README = "README.md"
BLOCK = re.compile(r"<!-- готовность: начало.*?<!-- готовность: конец -->", re.S)


def git(*args):
    r = subprocess.run(["git", "-c", "core.quotePath=false", "-C", PROJ, *args],
                       capture_output=True, text=True)
    return r.stdout if r.returncode == 0 else None


def changed(since):
    out = set()
    for line in (git("diff", "--name-only", "--no-renames", since) or "").splitlines():
        out.add(line)
    for line in (git("ls-files", "--others", "--exclude-standard") or "").splitlines():
        out.add(line)
    return sorted(out)


def allowed(path, patterns):
    return any(path == p or path.startswith(p.rstrip("/") + "/") or fnmatch.fnmatchcase(path, p)
               for p in patterns)


def readme_block_only(since):
    """README изменён только в блоке готовности, который пишет check_progress.py."""
    old = git("show", f"{since}:{README}")
    try:
        with open(os.path.join(PROJ, README), encoding="utf-8") as fh:
            new = fh.read()
    except OSError:
        return False
    return old is not None and BLOCK.sub("", old) == BLOCK.sub("", new)


def load():
    try:
        with open(SCOPE, encoding="utf-8") as fh:
            lines = fh.read().splitlines()
    except OSError:
        return None, None, []
    since = task = None
    patterns = []
    for line in lines:
        key, _, value = line.partition(" ")
        if key == "start":
            since = value
        elif key == "task":
            task = value
        elif key == "allow":
            patterns.append(value)
    return since, task, patterns


def start(task, patterns, since="HEAD"):
    head = (git("rev-parse", "--verify", since + "^{commit}") or "").strip()
    if not head:
        print(f"scope: {since} не найден в Git")
        return 2
    os.makedirs(os.path.dirname(SCOPE), exist_ok=True)
    with open(SCOPE, "w", encoding="utf-8") as fh:
        fh.write(f"start {head}\ntask {task}\n")
        for p in patterns:
            fh.write(f"allow {p}\n")
    print(f"Границы задачи «{task}»: от {head[:7]}, путей {len(patterns)} — {SCOPE[len(PROJ) + 1:]}")
    return 0


def check(since, task, patterns):
    if not git("rev-parse", "--verify", (since or "") + "^{commit}"):
        print(f"✗ Границы задачи: начало {since} не найдено в Git")
        return 2
    files = changed(since)
    stray = []
    for f in files:
        if allowed(f, patterns) or f in ALWAYS:
            continue
        if f == README and readme_block_only(since):
            continue
        stray.append(f)
    name = f"«{task}» " if task else ""
    if not stray:
        print(f"✓ Границы задачи {name}от {since[:7]}: изменено файлов {len(files)}, все в границах")
        return 0
    print(f"✗ Границы задачи {name}от {since[:7]}: посторонних файлов {len(stray)} из {len(files)}")
    for f in stray:
        print(f"    {f}")
    print("  Разрешено: " + ", ".join(patterns + ALWAYS + ["README.md (блок готовности)"]))
    print("  Каждый посторонний — убрать, объяснить в PR или спросить автора;"
          " что было лишним, а что нужным — в PR («сделано / осталось»).")
    return 1


def main():
    args = sys.argv[1:]
    if args and args[0] == "start":
        since = "HEAD"
        if len(args) > 2 and args[1] == "--from":
            since = args[2]
            args = args[:1] + args[3:]
        if len(args) < 3:
            print('scope: start [--from SHA] "<задача>" <путь>… — нужны название и хотя бы один путь')
            return 2
        return start(args[1], args[2:], since)
    if args and args[0] == "--since":
        if len(args) < 3:
            print("scope: --since SHA <путь>… — нужны начало и хотя бы один путь")
            return 2
        return check(args[1], None, args[2:])
    if args:
        print(f"scope: неизвестный ключ {args[0]} (есть start, --since)")
        return 2
    since, task, patterns = load()
    if not since:
        print('scope: границы задачи не заданы — scope_check.py start "<задача>" <путь>…')
        return 2
    return check(since, task, patterns)


if __name__ == "__main__":
    sys.exit(main())
