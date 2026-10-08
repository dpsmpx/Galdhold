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

Путь — файл, каталог (с «/» на конце) или шаблон: `*` и `?` — внутри
одного сегмента пути, `**` — через каталоги, `[…]` — набор; `./` в
начале не нужен. Раздел ROADMAP — путь с якорем:
`ROADMAP/ROADMAP.md#task-…` разрешает правки только внутри раздела
задачи (от её заголовка до следующего заголовка того же уровня или
выше).

Изменённое — коммиты от начала задачи, правки рабочего дерева и новые
файлы, кроме того, что принёс влитый в ветку после начала main
(task_changes: пересечение с изменениями от общего предка с main).
Без записи всегда разрешены `TODO.md`, отметка шага в
`ROADMAP/ROADMAP.md` (только смена флажка: `[ ]` ↔ `[x]`, у задачи
⬜ ↔ ✅, прежний `[+]` — тоже; в заголовке и в оглавлении) и
блок готовности в `README.md` (check_progress.py --write): их меняет
почти каждая задача (CLAUDE.md, «Работа над задачей»).

Это первая фаза шага 3 «Процесса работы ИИ-агента» (ROADMAP): проверка
только находит и ничего не запрещает. Посторонний файл — убрать,
объяснить в PR или спросить автора. Блокирующий хук PreToolUse — после
статистики ложных срабатываний: что нашла проверка и было ли это
лишним, записывается в PR («сделано / осталось»).

Код возврата: 0 — всё в границах, 1 — есть посторонние, 2 — границы не
заданы или ошибка.
"""
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.realpath(__file__))
PROJ = os.path.realpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
import check_progress  # noqa: E402

SCOPE = os.path.join(PROJ, "build", "task-scope.txt")
ALWAYS = ["TODO.md"]
ROADMAP = "ROADMAP/ROADMAP.md"
README = "README.md"
# Блок готовности — тот же, что пишет check_progress.py: одно место для
# его границ.
BLOCK = re.compile(re.escape(check_progress.BEGIN) + ".*?" + re.escape(check_progress.END), re.S)
FLAG = re.compile(r"\[[ +xX]\]|✅|⬜")
HEADING = re.compile(r"^(#{1,6})\s")


def git(*args):
    r = subprocess.run(["git", "-c", "core.quotePath=false", "-C", PROJ, *args],
                       capture_output=True, text=True)
    return r.stdout if r.returncode == 0 else None


def _diff_names(base):
    out = set((git("diff", "--name-only", "--no-renames", base) or "").splitlines())
    out |= set((git("ls-files", "--others", "--exclude-standard") or "").splitlines())
    return out


def main_base():
    for ref in ("origin/main", "main"):
        sha = git("merge-base", "HEAD", ref)
        if sha:
            return sha.strip()
    return None


def is_ancestor(a, b):
    return subprocess.run(["git", "-C", PROJ, "merge-base", "--is-ancestor", a, b],
                          capture_output=True).returncode == 0


def task_changes(since):
    """Файлы, изменённые с начала задачи, — без того, что принёс влитый в
    ветку после начала main: если общий предок с main ушёл за начало
    задачи, берётся пересечение с изменениями от него."""
    files = _diff_names(since)
    base = main_base()
    sha = (git("rev-parse", "--verify", since + "^{commit}") or "").strip()
    if base and sha and base != sha and is_ancestor(sha, base):
        files &= _diff_names(base)
    return files


def changed(since):
    return sorted(task_changes(since))


def _glob(pattern):
    """Шаблон пути в выражение: `*` и `?` — внутри сегмента, `**` —
    через каталоги, `[…]` — набор."""
    out, i = "", 0
    while i < len(pattern):
        c = pattern[i]
        if pattern.startswith("**", i):
            out += ".*"
            i += 2
            continue
        if c == "*":
            out += "[^/]*"
        elif c == "?":
            out += "[^/]"
        elif c == "[":
            j = pattern.find("]", i + 1)
            if j < 0:
                out += re.escape(c)
            else:
                out += "[" + pattern[i + 1:j].replace("\\", "\\\\") + "]"
                i = j
        else:
            out += re.escape(c)
        i += 1
    return re.compile(out + r"\Z")


def _clean(p):
    return p[2:] if p.startswith("./") else p


def allowed(path, patterns):
    path = _clean(path)
    for p in patterns:
        p = _clean(p)
        if "#" in p:
            continue   # раздел файла — проверяется по строкам (section_ok)
        if path == p or path.startswith(p.rstrip("/") + "/") or _glob(p).match(path):
            return True
    return False


def sections(text, anchors):
    """Диапазоны строк (с 1) разделов ROADMAP с этими якорями: от
    заголовка до следующего заголовка того же уровня или выше."""
    lines = text.splitlines()
    out = []
    for a in anchors:
        for i, line in enumerate(lines):
            m = HEADING.match(line)
            if m and f'<a id="{a}"></a>' in line:
                level, end = len(m.group(1)), len(lines)
                for j in range(i + 1, len(lines)):
                    n = HEADING.match(lines[j])
                    if n and len(n.group(1)) <= level:
                        end = j
                        break
                out.append((i + 1, end))
                break
    return out


def hunks(since, path):
    """[(строки удалённые, строки добавленные, начало в новом файле)]."""
    out, cur = [], None
    for line in (git("diff", "-U0", "--no-renames", since, "--", path) or "").splitlines():
        m = re.match(r"^@@ -\d+(?:,\d+)? \+(\d+)(?:,(\d+))? @@", line)
        if m:
            cur = ([], [], int(m.group(1)))
            out.append(cur)
        elif cur is not None and line.startswith("-") and not line.startswith("---"):
            cur[0].append(line[1:])
        elif cur is not None and line.startswith("+") and not line.startswith("+++"):
            cur[1].append(line[1:])
    return out


def roadmap_ok(since, patterns):
    """ROADMAP изменён только сменой флажков шагов и внутри разрешённых
    разделов (путь с якорем)."""
    anchors = [p.split("#", 1)[1] for p in map(_clean, patterns)
               if p.startswith(ROADMAP + "#")]
    try:
        with open(os.path.join(PROJ, ROADMAP), encoding="utf-8") as fh:
            new = fh.read()
    except OSError:
        return False
    ranges = sections(new, anchors)
    for old, add, at in hunks(since, ROADMAP):
        lines = range(at, at + max(len(add), 1))
        if ranges and all(any(a <= n <= b for a, b in ranges) for n in lines):
            continue
        if len(old) == len(add) and old and all(
                FLAG.sub("[]", o) == FLAG.sub("[]", n) for o, n in zip(old, add)):
            continue
        return False
    return True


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
        if f == ROADMAP and roadmap_ok(since, patterns):
            continue
        stray.append(f)
    name = f"«{task}» " if task else ""
    if not stray:
        print(f"✓ Границы задачи {name}от {since[:7]}: изменено файлов {len(files)}, все в границах")
        return 0
    print(f"✗ Границы задачи {name}от {since[:7]}: посторонних файлов {len(stray)} из {len(files)}")
    for f in stray:
        print(f"    {f}")
    print("  Разрешено: " + ", ".join(patterns + ALWAYS + ["README.md (блок готовности)",
                                                       "ROADMAP/ROADMAP.md (флажки шагов)"]))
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
