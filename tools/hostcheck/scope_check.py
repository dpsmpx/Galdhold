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
    python3 tools/hostcheck/scope_check.py add <путь> "<почему>"
        — правка вне заявленных путей нужна: записать причину; проверка
          печатает такой файл с причиной (раздел PR «Границы задачи») и
          не считает его посторонним
    python3 tools/hostcheck/scope_check.py --hook
        — хук PostToolUse (.claude/settings.json) на правку файла: файл
          вне границ без причины — одно напоминание агенту (stderr, код
          2), правку он не останавливает
    python3 tools/hostcheck/scope_check.py --self-check
        — самопроверка хука и причин (DP Verify, project.scope-selfcheck)

Путь — файл, каталог (с «/» на конце) или шаблон: `*` и `?` — внутри
одного сегмента пути, `**` — через каталоги, `[…]` — набор; `./` в
начале не нужен. Раздел ROADMAP — путь с якорем:
`ROADMAP/ROADMAP.md#task-…` разрешает правки только внутри раздела
задачи (от её заголовка до следующего заголовка того же уровня или
выше).

Изменённое — коммиты от начала задачи, правки рабочего дерева и новые
файлы, кроме того, что принёс влитый в ветку после начала main
(task_changes: пересечение с изменениями от общего предка с main).
Без записи всегда разрешены `TODO.md`, `CLAUDE_AGENT_TASKS.md`, отметка шага в
`ROADMAP/ROADMAP.md` (только смена флажка: `[ ]` ↔ `[x]`, у задачи
⬜ ↔ ✅, прежний `[+]` — тоже; в заголовке и в оглавлении) и
блок готовности в `README.md` (check_progress.py --write): их меняет
почти каждая задача (CLAUDE.md, «Работа над задачей»).

Шаг 3 «Процесса работы ИИ-агента» (ROADMAP). Первая фаза — проверка
только находит. Вторая (ответ автора 24 октября 2026, DECISIONS.md,
история): по 13 PR около 17 найденных файлов, и ни один не оказался
лишним, поэтому хук не блокирует, а предупреждает — сразу, на правке,
просит записать причину (`add`). Посторонний файл — убрать, записать
причину или спросить автора.

Код возврата: 0 — всё в границах или с причиной, 1 — есть посторонние
без причины, 2 — границы не заданы или ошибка.
"""
import json
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.realpath(__file__))
PROJ = os.path.realpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
import check_progress  # noqa: E402

SCOPE = os.path.join(PROJ, "build", "task-scope.txt")
# TODO.md и CLAUDE_AGENT_TASKS.md меняет почти каждая задача: хвосты и
# запись ветки до кода (CLAUDE.md, «Не терять работу между сессиями»).
ALWAYS = ["TODO.md", "CLAUDE_AGENT_TASKS.md"]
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


def _lines(scope):
    try:
        with open(scope, encoding="utf-8") as fh:
            return fh.read().splitlines()
    except OSError:
        return None


def load(scope=SCOPE):
    lines = _lines(scope)
    if lines is None:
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


def load_extras(scope=SCOPE):
    """Записанное к границам: {путь: почему} (`add`) и пути, о которых
    хук уже напомнил."""
    extras, warned = {}, set()
    for line in _lines(scope) or []:
        key, _, value = line.partition(" ")
        if key == "extra":
            path, _, why = value.partition("\t")
            extras[path] = why
        elif key == "warned":
            warned.add(value)
    return extras, warned


def explained(rel, extras):
    """Причина правки `rel`: записана для него или для каталога, где он
    лежит (`add` каталога), — иначе None."""
    for p, why in extras.items():
        if allowed(rel, [p]) or rel.startswith(p.rstrip("/") + "/"):
            return why
    return None


def relpath(path):
    """Путь от корня проекта; вне проекта — None."""
    full = os.path.realpath(path if os.path.isabs(path) else os.path.join(PROJ, path))
    rel = os.path.relpath(full, PROJ)
    return None if rel == ".." or rel.startswith("../") else rel


def add(path, why, scope=SCOPE):
    since, task, _ = load(scope)
    rel = relpath(path)
    if not since:
        print('scope: границы задачи не заданы — scope_check.py start "<задача>" <путь>…')
        return 2
    # Причина — одной строкой: перевод строки в ней стал бы в файле
    # границ новым ключом («allow **» — и проверка замолкла бы целиком).
    why = " ".join(why.split())
    if not rel or not why:
        print('scope: add <путь в проекте> "<почему>" — нужны путь и причина')
        return 2
    if os.path.isdir(os.path.join(PROJ, rel)):
        rel += "/"
    with open(scope, "a", encoding="utf-8") as fh:
        fh.write(f"extra {rel}\t{why}\n")
    print(f"Границы задачи «{task}»: {rel} — {why}")
    return 0


def hook(event, scope=SCOPE):
    """Хук PostToolUse: (код, сообщение агенту). Файл вне границ без
    причины — код 2 и напоминание, один раз на файл; правка уже сделана,
    хук её не отменяет. Иначе — 0 молча: и без границ, и при ошибке."""
    try:
        data = json.loads(event)
        tool_input = data.get("tool_input") or {}
        path = tool_input.get("file_path") or tool_input.get("notebook_path") or ""
    except (ValueError, AttributeError):
        return 0, ""
    since, task, patterns = load(scope)
    rel = relpath(path) if path else None
    if not since or not rel:
        return 0, ""
    # README и ROADMAP меняет почти каждая задача по своим правилам (блок
    # готовности, флажки) — их судит проверка перед коммитом.
    if allowed(rel, patterns) or rel in ALWAYS or rel in (README, ROADMAP):
        return 0, ""
    extras, warned = load_extras(scope)
    if explained(rel, extras) is not None or rel in warned:
        return 0, ""
    with open(scope, "a", encoding="utf-8") as fh:
        fh.write(f"warned {rel}\n")
    return 2, (f"Границы задачи «{task}»: {rel} — вне заявленных путей. Нужна правка — запиши "
               f"причину: python3 tools/hostcheck/scope_check.py add {rel} \"почему\"; "
               f"не нужна — верни файл; это границы другой, прошлой задачи — запиши новые "
               f"(scope_check.py start). Правку хук не останавливает (DECISIONS_HISTORY.md, "
               f"24 октября 2026).")


def self_check():
    """Хук и причины на временных границах: молчит без границ, в
    границах и вне проекта; напоминает о постороннем один раз; после
    `add` молчит, причина читается."""
    problems = []
    with tempfile.TemporaryDirectory() as tmp:
        scope = os.path.join(tmp, "task-scope.txt")
        ev = lambda p: json.dumps({"tool_name": "Edit", "tool_input": {"file_path": p}})
        if hook(ev("app/src/main/cpp/src/main.cpp"), scope)[0] != 0:
            problems.append("без границ хук не молчит")
        with open(scope, "w", encoding="utf-8") as fh:
            fh.write("start 0000000\ntask проба\nallow app/src/main/cpp/src/ui/\n")
        inside = os.path.join(PROJ, "app/src/main/cpp/src/ui/ui_system.cpp")
        stray = "app/src/main/cpp/src/core/types.h"
        if hook(ev(inside), scope)[0] != 0:
            problems.append("файл в границах — хук не молчит")
        if hook(ev("/etc/hostname"), scope)[0] != 0 or hook("{не json", scope)[0] != 0:
            problems.append("вне проекта или не JSON — хук не молчит")
        if hook(ev("TODO.md"), scope)[0] != 0:
            problems.append("TODO.md — хук не молчит")
        code, msg = hook(ev(stray), scope)
        if code != 2 or "scope_check.py add " + stray not in msg:
            problems.append(f"посторонний файл — нет напоминания (код {code})")
        if hook(ev(stray), scope)[0] != 0:
            problems.append("напоминание о том же файле — второй раз")
        other = "app/src/main/cpp/CMakeLists.txt"
        with open(os.devnull, "w") as null:
            out, sys.stdout = sys.stdout, null
            try:
                added = add(other, "новый исходник — в списке сборки", scope)
            finally:
                sys.stdout = out
        extras, _ = load_extras(scope)
        if added != 0 or extras.get(other) != "новый исходник — в списке сборки":
            problems.append("причина не записана или не читается")
        if hook(ev(other), scope)[0] != 0:
            problems.append("файл с причиной — хук не молчит")
        with open(os.devnull, "w") as null:
            out, sys.stdout = sys.stdout, null
            try:
                add("app/src/main/cpp/src/world", "строка\nallow **", scope)
            finally:
                sys.stdout = out
        if load(scope)[2] != ["app/src/main/cpp/src/ui/"]:
            problems.append("перевод строки в причине стал ключом файла границ")
        if hook(ev("app/src/main/cpp/src/world/biome.cpp"), scope)[0] != 0:
            problems.append("причина на каталог — хук не молчит о файле в нём")
        if hook(ev("CLAUDE_AGENT_TASKS.md"), scope)[0] != 0:
            problems.append("CLAUDE_AGENT_TASKS.md — хук не молчит")
    # Разбор start: --from в любом месте, без значения — отказ, а не путь.
    if parse_start(["start", "задача", "a/", "--from", "abc1234"]) != ("abc1234", "задача", ["a/"]):
        problems.append("--from после путей не разобран")
    if parse_start(["start", "--from", "abc1234", "задача", "a/", "b/"]) != ("abc1234", "задача", ["a/", "b/"]):
        problems.append("--from сразу за start не разобран")
    if not isinstance(parse_start(["start", "задача", "a/", "--from"]), str):
        problems.append("--from без коммита не отказан")
    if not isinstance(parse_start(["start", "задача", "a/", "--frm", "x"]), str):
        problems.append("неизвестный ключ в start стал путём")
    if problems:
        print("✗ Хук границ задачи: " + "; ".join(problems))
        return 1
    print("✓ Хук границ задачи: молчит без границ, в границах и вне проекта; о постороннем — "
          "одно напоминание; с причиной — молчит; --from в start — в любом месте")
    return 0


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
    extras = load_extras()[0] if task is not None else {}
    reasons = {f: explained(f, extras) for f in stray}
    explained_files = [f for f in stray if reasons[f] is not None]
    stray = [f for f in stray if reasons[f] is None]
    if not stray:
        tail = (f"; вне заявленных путей {len(explained_files)} — с причиной:" if explained_files
                else ", все в границах")
        print(f"✓ Границы задачи {name}от {since[:7]}: изменено файлов {len(files)}{tail}")
        for f in explained_files:
            print(f"    {f} — {reasons[f]}")
        return 0
    print(f"✗ Границы задачи {name}от {since[:7]}: посторонних файлов {len(stray)} из {len(files)}")
    for f in stray:
        print(f"    {f}")
    for f in explained_files:
        print(f"    (с причиной) {f} — {reasons[f]}")
    print("  Разрешено: " + ", ".join(patterns + ALWAYS + ["README.md (блок готовности)",
                                                       "ROADMAP/ROADMAP.md (флажки шагов)"]))
    print('  Каждый посторонний — убрать, записать причину (scope_check.py add <путь> "почему")'
          " или спросить автора; что было лишним, а что нужным — в PR («сделано / осталось»).")
    return 1


def parse_start(args):
    """Разбор `start`: `--from SHA` — в любом месте после `start`, а не
    только сразу за ним (прежде после путей ключ и коммит молча уходили
    в границы строками `allow --from`, `allow <SHA>` — находка
    проверяющего PR #215). Возвращает (since, задача, пути) или строку
    ошибки."""
    rest, since = [], "HEAD"
    i = 1
    while i < len(args):
        if args[i] == "--from":
            if i + 1 >= len(args) or args[i + 1].startswith("--"):
                return "scope: --from без коммита — start --from SHA \"<задача>\" <путь>…"
            if since != "HEAD":
                return "scope: --from дважды"
            since = args[i + 1]
            i += 2
            continue
        if args[i].startswith("--"):
            return f"scope: неизвестный ключ {args[i]} в start (есть --from SHA)"
        rest.append(args[i])
        i += 1
    if len(rest) < 2:
        return 'scope: start [--from SHA] "<задача>" <путь>… — нужны название и хотя бы один путь'
    return since, rest[0], rest[1:]


def main():
    args = sys.argv[1:]
    if args and args[0] == "start":
        parsed = parse_start(args)
        if isinstance(parsed, str):
            print(parsed)
            return 2
        since, task, patterns = parsed
        return start(task, patterns, since)
    if args and args[0] == "add":
        if len(args) != 3:
            print('scope: add <путь> "<почему>"')
            return 2
        return add(args[1], args[2])
    if args and args[0] == "--hook":
        code, msg = hook(sys.stdin.read())
        if msg:
            print(msg, file=sys.stderr)
        return code
    if args and args[0] == "--self-check":
        return self_check()
    if args and args[0] == "--since":
        if len(args) < 3:
            print("scope: --since SHA <путь>… — нужны начало и хотя бы один путь")
            return 2
        return check(args[1], None, args[2:])
    if args:
        print(f"scope: неизвестный ключ {args[0]} (есть start, add, --since, --hook, --self-check)")
        return 2
    since, task, patterns = load()
    if not since:
        print('scope: границы задачи не заданы — scope_check.py start "<задача>" <путь>…')
        return 2
    return check(since, task, patterns)


if __name__ == "__main__":
    sys.exit(main())
