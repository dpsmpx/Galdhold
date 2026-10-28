#!/usr/bin/env python3
"""Краткий вывод проверки: полный журнал — в файл, на экран — итог.

    python3 tools/hostcheck/brief.py <имя> <команда> [аргументы...]

Так его вызывают `quick.sh --brief`, прямые вызовы `run.sh --brief`
(`--engine`, `--game`, `--tsan`…) и команда профиля DP Verify
`project.hostcheck` (`tools/dpverify.toml`, DECISIONS.md, Р21): вывод
проверки в тысячи строк агенту не нужен, а нужен итог. DP Verify
показывает первую строку итога — в ней и класс задачи, если его
напечатал affected.py.

- Журнал целиком — build/logs/<имя>-<коммит>[-dirty]-<время>.log и
  копия build/logs/<имя>-last.log; от каждой проверки хранятся
  последние десять. Первая строка журнала — «brief: ключи — …» (у
  полного прогона — «нет», у его части — «--part N»: из ключей или из
  HOSTCHECK_PART), последняя — «brief: код возврата N»; если
  во время прогона менялись коммит или дерево — перед ней строка об
  этом.
- Зелёный: счёт — шаги (и какие пропущены), проверки «X из Y» — и путь
  к журналу.
- Красный: шаг, на котором упало, первый сбой с двумя строками после
  него и хвост журнала (BRIEF_TAIL строк, по умолчанию 40).

Код возврата — код самой проверки.
"""
import os
import re
import shutil
import subprocess
import sys
import time

PROJ = os.path.realpath(os.path.join(os.path.dirname(__file__), "..", ".."))
LOGS = os.path.join(PROJ, "build", "logs")

# Признаки сбоя: ошибки компилятора и линкера, проваленные проверки
# логики (check.h: «FAIL …», «ПРОВАЛЕНО»), строки «✗» шагов hostcheck,
# итог развёрток («ПРОВАЛ»), падения процесса и Python.
FAILURE = re.compile(
    r"error:|ошибка:|undefined reference|^\s*FAIL\b|^✗|ПРОВАЛ|ПЛОХО"
    r"|ERROR: [A-Za-z]+Sanitizer|WARNING: ThreadSanitizer"
    r"|Assertion|Segmentation fault|Aborted|core dumped|^Traceback ")
STEP = re.compile(r"^==> ")
TOTAL = re.compile(r"итог: (\d+) из (\d+) проверок")


def git(*args):
    r = subprocess.run(["git", "-C", PROJ, *args], capture_output=True, text=True)
    return r.stdout.strip() if r.returncode == 0 else ""


def log_name(name):
    sha = git("rev-parse", "--short", "HEAD") or "nogit"
    dirty = "-dirty" if git("status", "--porcelain", "--untracked-files=no") else ""
    stamp = time.strftime("%Y%m%d-%H%M%S")
    return os.path.join(LOGS, f"{name}-{sha}{dirty}-{stamp}.log")


def duration(sec):
    sec = int(round(sec))
    return f"{sec // 60} мин {sec % 60} с" if sec >= 60 else f"{sec} с"


def first_failure(lines):
    """Номер строки первого сбоя — только в последнем шаге: прогон
    остановился на нём, а «FAIL» и «✗» раньше бывают и в зелёных шагах
    (самопроверки, ожидаемые отказы). Не нашлось — None: тогда смотреть
    хвост журнала."""
    last_step = max((i for i, l in enumerate(lines) if STEP.match(l)), default=0)
    for i in range(last_step, len(lines)):
        if FAILURE.search(lines[i]):
            return i
    return None


def step_of(lines, at):
    for i in range(at, -1, -1):
        if STEP.match(lines[i]):
            return lines[i][4:].rstrip(".").strip()
    return None


def choice(lines):
    """Что выбрал affected.py — класс задачи, полный прогон или по
    изменениям."""
    for l in lines:
        if l.startswith(("Класс задачи: ", "Выбор: ")):
            print(f"  {l}")
        if l.startswith("Выбор: "):
            return


def task_class(lines):
    """«; класс задачи — …» для строки итога, если его напечатал
    affected.py («Класс задачи: обычная (…) — …»)."""
    for l in lines:
        if l.startswith("Класс задачи: "):
            return "; класс задачи — " + l[len("Класс задачи: "):].split(" ", 1)[0]
    return ""


def green(name, lines, spent, rel):
    steps = [l for l in lines if STEP.match(l)]
    skipped = [l[4:].strip() for l in steps if "пропущен" in l]
    passed = total = 0
    for l in lines:
        m = TOTAL.search(l)
        if m:
            passed += int(m.group(1))
            total += int(m.group(2))
    parts = []
    if steps:
        parts.append(f"шагов {len(steps)}" + (f" (пропущено {len(skipped)})" if skipped else ""))
    if total:
        parts.append(f"проверок {passed} из {total}")
    print(f"✓ {name}: зелёный за {duration(spent)}" + (" — " + ", ".join(parts) if parts else "")
          + task_class(lines))
    choice(lines)
    for s in skipped:
        print(f"  пропущено: {s}")
    print(f"  журнал: {rel}")


def red(name, lines, spent, rel, code):
    tail = int(os.environ.get("BRIEF_TAIL", "40"))
    print(f"✗ {name}: красный за {duration(spent)}, код {code}" + task_class(lines))
    choice(lines)
    at = first_failure(lines)
    if at is not None:
        step = step_of(lines, at)
        if step:
            print(f"  шаг: {step}")
        print("  первый сбой:")
        for l in lines[at:at + 3]:
            print(f"    {l}")
    else:
        step = step_of(lines, len(lines) - 1) if lines else None
        if step:
            print(f"  шаг: {step}")
        print("  сбой в последнем шаге не опознан — см. хвост журнала")
    print(f"  хвост журнала (строк: {min(tail, len(lines))}):")
    for l in lines[-tail:]:
        print(f"    {l}")
    print(f"  журнал: {rel}")


def prune(name, keep=10):
    """Журналы копятся в build/: от каждой проверки — последние keep."""
    mine = sorted((f for f in os.listdir(LOGS)
                   if f.startswith(name + "-") and f.endswith(".log")
                   and f != f"{name}-last.log"),
                  key=lambda f: os.path.getmtime(os.path.join(LOGS, f)))
    for f in mine[:-keep] if len(mine) > keep else []:
        os.remove(os.path.join(LOGS, f))


def main():
    if len(sys.argv) < 3:
        print("brief: нужно имя и команда: brief.py <имя> <команда> [аргументы...]")
        return 2
    name, cmd = sys.argv[1], sys.argv[2:]
    os.makedirs(LOGS, exist_ok=True)
    path = log_name(name)
    rel = os.path.relpath(path, PROJ)
    print(f"{name}: идёт, журнал — {rel}", flush=True)

    # Ключи и состояние дерева в начале: по ним видно, полный ли это
    # прогон и проверил ли он ровно этот коммит (check_readme.py).
    # Часть полного прогона, переданная окружением (run.sh --ci --part N
    # через DP Verify), — тоже ключ: журнал части — не прогон целиком.
    args = cmd[1:]
    part = os.environ.get("HOSTCHECK_PART", "")
    if part not in ("", "0") and "--part" not in args:
        args = args + ["--part", part]
    keys = " ".join(args) or "нет"
    state = (git("rev-parse", "HEAD"), git("status", "--porcelain", "--untracked-files=no"))
    begin = time.monotonic()
    with open(path, "wb") as out:
        out.write(f"brief: ключи — {keys}\n".encode())
        out.flush()
        try:
            code = subprocess.run(cmd, stdout=out, stderr=subprocess.STDOUT,
                                  cwd=PROJ).returncode
        except KeyboardInterrupt:
            code = 130
        except OSError as e:
            out.write(f"brief: не запустилось: {e}\n".encode())
            code = 127
    if code < 0:  # убит сигналом — код, как у оболочки
        code = 128 - code
    spent = time.monotonic() - begin
    # Исход — последней строкой журнала: по нему другие инструменты
    # находят зелёный прогон (check_readme.py — проверки для README).
    # Коммит или правка во время прогона — он проверил смесь: такой
    # прогон помечается и для вливания не годится.
    with open(path, "ab") as out:
        if (git("rev-parse", "HEAD"), git("status", "--porcelain", "--untracked-files=no")) != state:
            out.write("\nbrief: дерево менялось во время прогона — для вливания он не годится\n".encode())
        out.write(f"\nbrief: код возврата {code}\n".encode())
    shutil.copyfile(path, os.path.join(LOGS, f"{name}-last.log"))
    prune(name)

    with open(path, encoding="utf-8", errors="replace") as f:
        lines = f.read().splitlines()
    if code == 0:
        green(name, lines, spent, rel)
    else:
        red(name, lines, spent, rel, code)
    return code


if __name__ == "__main__":
    sys.exit(main())
