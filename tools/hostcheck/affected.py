#!/usr/bin/env python3
"""hostcheck по изменениям: только то, что задели изменённые файлы.

    ./tools/hostcheck/run.sh --affected [--brief]   — так его зовут
    python3 tools/hostcheck/affected.py [--base REF] [--plan] [--files Ф…]
    python3 tools/hostcheck/affected.py --self-check

    --base REF  — от чего считать изменения; по умолчанию — от начала
                  задачи, если оно записано (scope_check.py start), иначе
                  от общего предка с origin/main (иначе с main)
    --plan      — только напечатать выбор, ничего не запускать
    --files Ф…  — взять эти файлы вместо изменений в Git
    --self-check — проверить сам выбор: каждая проверка из RUN найдена в
                  файлах проверок (иначе её не выберет никто), правила
                  полного прогона на месте; это шаг run.sh

Изменения — коммиты ветки от общего предка, правки рабочего дерева и
новые файлы. Каждый файл относится к подсистеме, подсистема — к
проверкам:

- полный прогон (run.sh) — случаи из «Когда полный hostcheck»
  (CLAUDE.md): сборка и CI, CMake, проверочная сборка hostcheck, ядро,
  сохранения, состояние мира, Vulkan, рендер и шейдеры, платформа и
  точка входа, общий заголовок, новый или удалённый исходник, а также
  всё, что не узнано;
- документы — статические проверки;
- контент TOML, общие файлы проверок — все проверки игры;
- исходник подсистемы — сборка (quick.sh пересобирает всё, что от
  файла зависит) и проверки, которые касаются подсистемы: в их теле
  (и в теле вызванных ими помощников) есть её пространство имён или
  путь к файлу. Подсистема — пространства имён самого файла и тех, кто
  включает его заголовок: поведение меняется и у вызывающих;
- файл проверок — проверки, которые в нём определены;
- задет движок (карта check_engine_boundary.py) — все проверки движка
  (они идут секунды).

Статические проверки (~5 с) идут всегда. Порядок — как у run.sh, и
первый сбой останавливает прогон.
"""
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.realpath(__file__))
PROJ = os.path.realpath(os.path.join(HERE, "..", ".."))
SRC_PREFIX = "app/src/main/cpp/src/"
SRC = os.path.join(PROJ, SRC_PREFIX)
sys.path.insert(0, HERE)
import check_engine_boundary as boundary  # noqa: E402
import scope_check  # noqa: E402

# Заголовок общий, если от него зависит (прямо или через другие
# заголовки) не меньше этой доли исходников: правка в нём — та же
# пересборка почти всего, что и правка ядра.
SHARED_HEADER_SHARE = 0.25

# Полный прогон: (шаблон пути, причина). Первый подошедший решает.
FULL = [
    (r"^\.github/", "сборка и CI"),
    (r"(^|/)CMakeLists\.txt$|\.cmake$", "сборка и CI: CMake"),
    (r"(^|/)(gradle/|gradlew|[^/]*\.gradle(\.kts)?$|gradle\.properties$)", "сборка и CI: Gradle"),
    (r"^\.claude/", "сборка и CI: хуки сессии"),
    (r"^tools/deps\.sh$", "сборка и CI: зависимости"),
    (r"^tools/hostcheck/(run\.sh|quick\.sh|brief\.py|affected\.py|scope_check\.py|stubs\.c|include/|javastub/)",
     "сборка и CI: сам hostcheck"),
    (r"^" + SRC_PREFIX + r"core/", "ядро"),
    (r"^" + SRC_PREFIX + r"save/", "сохранение и загрузка"),
    (r"^" + SRC_PREFIX + r"world/", "состояние мира"),
    (r"^" + SRC_PREFIX + r"(vk|render)/", "Vulkan и рендер"),
    (r"^app/src/main/cpp/shaders/", "шейдеры"),
    (r"^" + SRC_PREFIX + r"platform/", "платформенный слой"),
    (r"^" + SRC_PREFIX + r"main\.cpp$", "платформенный слой: точка входа"),
    (r"^app/src/main/(java/|res/|AndroidManifest\.xml$)", "платформенный слой: Android"),
    (r"^polygon/", "полигон движка"),
]

# Документы: им хватает статических проверок.
DOCS = re.compile(r"(^|/)[^/]+\.md$|^LICENSE(_ru)?$|^app/src/main/legal/")
CONTENT = re.compile(r"^app/src/main/data/")
STATIC_SCRIPT = re.compile(r"^tools/hostcheck/(check_[a-z_]+|find_unused)\.py$")
TEST_FILE = re.compile(r"^tools/hostcheck/(tests_[a-z_]+\.cpp|engine_tests\.cpp)$")
GAME_TESTS_ALL = {"tools/hostcheck/tests_main.cpp", "tools/hostcheck/tests_common.h"}
ALL_TESTS = {"tools/hostcheck/check.h"}

# Статические проверки — те же и в том же порядке, что в run.sh.
STATIC = [
    ("Граница движка", ["check_engine_boundary.py"]),
    ("Уведомления сторонних лицензий", ["check_notices.py"]),
    ("Секреты в репозитории", ["check_secrets.py"]),
    ("Растровые изображения", ["check_raster.py"]),
    ("Готовность в README", ["check_progress.py"]),
    ("Выбор проверок по изменениям", ["affected.py", "--self-check"]),
    ("Вершинные форматы", ["check_shaders.py"]),
    ("Недостающие #include", ["check_includes.py"]),
    ("Дескрипторы конвейеров", ["check_bindings.py"]),
    ("Таблицы строк", ["check_localization.py"]),
    ("Обход граней", ["check_winding.py"]),
    ("Уровни Android API", ["check_android_api.py"]),
    ("Мёртвый код", ["find_unused.py", "--strict"]),
]


# ---------------------------------------------------------------- Git

def git(*args):
    r = subprocess.run(["git", "-c", "core.quotePath=false", "-C", PROJ, *args],
                       capture_output=True, text=True)
    return r.stdout if r.returncode == 0 else None


def base_commit(ref):
    if ref:
        sha = git("rev-parse", "--verify", ref + "^{commit}")
        return (sha.strip(), ref) if sha else (None, ref)
    # Начало задачи — если записано и лежит в истории HEAD.
    start, task, _ = scope_check.load()
    if start and subprocess.run(["git", "-C", PROJ, "merge-base", "--is-ancestor", start, "HEAD"],
                                capture_output=True).returncode == 0:
        return start, f"начала задачи «{task}»"
    for main in ("origin/main", "main"):
        sha = git("merge-base", "HEAD", main)
        if sha:
            return sha.strip(), main
    return None, "origin/main"


def changes(base):
    """[(путь, статус)] — от base до рабочего дерева и новые файлы."""
    out = {}
    for line in (git("diff", "--name-status", "--no-renames", base) or "").splitlines():
        status, _, path = line.partition("\t")
        out[path] = status[:1]
    for path in (git("ls-files", "--others", "--exclude-standard") or "").splitlines():
        out[path] = "A"
    return sorted(out.items())


# --------------------------------------------------- граф включений

def src_files():
    for root, _, files in os.walk(SRC):
        for f in files:
            if f.endswith((".cpp", ".h")):
                yield os.path.relpath(os.path.join(root, f), SRC).replace(os.sep, "/")


def read(path):
    try:
        with open(path, encoding="utf-8", errors="replace") as fh:
            return fh.read()
    except OSError:
        return ""


class Includes:
    """Кто кого включает в src/: прямо и через заголовки."""

    def __init__(self):
        self.files = sorted(src_files())
        self.direct = {f: set() for f in self.files}   # файл -> его включения
        self.users = {f: set() for f in self.files}    # заголовок -> кто включает
        for f in self.files:
            for inc in boundary.INCLUDE.findall(read(os.path.join(SRC, f))):
                r = boundary.resolve(f, inc)
                if r and r in self.users:
                    self.direct[f].add(r)
                    self.users[r].add(f)
        self.sources = [f for f in self.files if f.endswith(".cpp")]

    def dependents(self, header):
        """Исходники .cpp, которые зависят от заголовка прямо или через другие."""
        seen, todo = set(), [header]
        while todo:
            for u in self.users.get(todo.pop(), ()):
                if u not in seen:
                    seen.add(u)
                    todo.append(u)
        return {f for f in seen if f.endswith(".cpp")}


def namespaces(text):
    """Пространства имён, объявленные в тексте: `namespace a::b {` → a, b."""
    out = set()
    for full in re.findall(r"^\s*namespace\s+([A-Za-z_][\w:]*)\s*\{", text, re.M):
        out.update(p for p in full.split("::") if p)
    return out


# ---------------------------------------------------- проверки логики

def blank(text):
    """Комментарии, строки, символы и директивы препроцессора — пробелами
    той же длины: остаются код и переводы строк."""
    out, i, n = list(text), 0, len(text)
    while i < n:
        c = text[i]
        if c == "#" and text[text.rfind("\n", 0, i) + 1:i].strip() == "":
            j = i
            while True:
                j = text.find("\n", j)
                if j < 0 or text[j - 1] != "\\":
                    break
                j += 1
            j = n if j < 0 else j
        elif text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
        elif c == "R" and text.startswith('R"', i) and not (i and (text[i - 1].isalnum() or text[i - 1] == "_")):
            k = text.find("(", i)
            delim = ")" + text[i + 2:k] + '"'
            j = text.find(delim, k)
            j = n if j < 0 else j + len(delim)
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            j += 1
        else:
            i += 1
            continue
        for k in range(i, min(j, n)):
            if out[k] != "\n":
                out[k] = " "
        i = j
    return "".join(out)


SIGNATURE = re.compile(r"([A-Za-z_]\w*)\s*\([^{};]*\)\s*(const\s*)?(noexcept\s*)?(->\s*[\w:<>&*\s]+)?$")


def functions(text):
    """{имя: [(код без строк, исходный текст)]} — функции верхнего уровня."""
    code = blank(text)
    found = {}
    stack, seg, start, name = [], 0, 0, None
    for i, c in enumerate(code):
        in_block = "blk" in stack
        if c == "{":
            if not in_block:
                head = code[seg:i]
                if re.match(r"\s*(namespace\b|extern\s*$)", head) or \
                        re.search(r'extern\s+"C"\s*$', text[seg:i]):
                    stack.append("ns")
                    seg = i + 1
                    continue
                kind = re.match(r"\s*(?:template\s*<[^>]*>\s*)?(struct|class|enum|union)\b", head)
                m = None if kind else SIGNATURE.search(head.strip())
                name, start = (m.group(1) if m else None), i
            stack.append("blk")
        elif c == "}" and stack:
            kind = stack.pop()
            if kind == "blk" and "blk" not in stack:
                if name:
                    found.setdefault(name, []).append((code[start:i + 1], text[start:i + 1]))
                name = None
            if "blk" not in stack:
                seg = i + 1
        elif c == ";" and not in_block:
            seg = i + 1
    return found


class Tests:
    """Проверки логики: что каждая задевает — с помощниками, которых зовёт."""

    def __init__(self):
        hc = os.path.join(PROJ, "tools", "hostcheck")
        game_runs = re.findall(r"^\s*RUN\((\w+)\)", read(os.path.join(hc, "tests_main.cpp")), re.M)
        engine_runs = re.findall(r"^\s*RUN\((\w+)\)", read(os.path.join(hc, "engine_tests.cpp")), re.M)
        self.binary = {t: "game" for t in game_runs}
        self.binary.update({t: "engine" for t in engine_runs})
        self.home = {}      # проверка -> файл, где определена
        self.ns = {}        # проверка -> пространства имён в теле с помощниками
        self.paths = {}     # проверка -> строки-пути в теле с помощниками

        common = functions(read(os.path.join(hc, "tests_common.h")))
        files = sorted(f for f in os.listdir(hc) if re.match(r"tests_\w+\.cpp$|engine_tests\.cpp$", f))
        for f in files:
            own = functions(read(os.path.join(hc, f)))
            pool = dict(common) if f != "engine_tests.cpp" else {}
            pool.update(own)
            info = {}
            for fname, bodies in pool.items():
                code = " ".join(b[0] for b in bodies)
                raw = " ".join(b[1] for b in bodies)
                info[fname] = (
                    set(re.findall(r"\b([A-Za-z_]\w*)\s*::", code)),
                    {s for s in re.findall(r'"([^"\n]+)"', raw) if "/" in s or s.endswith((".cpp", ".h"))},
                    set(re.findall(r"\b([A-Za-z_]\w*)\s*\(", code)) & set(pool) - {fname},
                )
            for t in own:
                if t not in self.binary:
                    continue
                ns, paths, seen, todo = set(), set(), {t}, [t]
                while todo:
                    n_, p_, calls = info[todo.pop()]
                    ns |= n_
                    paths |= p_
                    for c in calls - seen:
                        seen.add(c)
                        todo.append(c)
                self.home[t] = "tools/hostcheck/" + f
                self.ns[t], self.paths[t] = ns, paths

    def touching(self, spaces, path):
        rel = path[len(SRC_PREFIX):] if path.startswith(SRC_PREFIX) else path
        out = set()
        for t, ns in self.ns.items():
            if ns & spaces or any(p.endswith(rel) or rel.endswith(p) for p in self.paths[t]
                                  if "/" in p):
                out.add(t)
        return out


# --------------------------------------------------------------- выбор

class Plan:
    def __init__(self):
        self.full = []            # (путь, причина)
        self.notes = []           # (путь, что с ним)
        self.game = set()         # выбранные проверки игры
        self.engine = set()
        self.all_game = False
        self.all_engine = False
        self.build_game = False
        self.build_engine = False


def choose(paths, inc, tests):
    plan = Plan()
    shared_min = SHARED_HEADER_SHARE * len(inc.sources)
    for path, status in paths:
        reason = next((why for pat, why in FULL if re.search(pat, path)), None)
        if reason:
            plan.full.append((path, reason))
            continue
        if path.startswith(SRC_PREFIX):
            rel = path[len(SRC_PREFIX):]
            if status in "AD" and rel.endswith(".cpp"):
                plan.full.append((path, "состав сборки: исходник " + ("добавлен" if status == "A" else "удалён")))
                continue
            if not rel.endswith((".cpp", ".h")):
                plan.full.append((path, "неизвестно: файл в исходниках, но не .cpp и не .h"))
                continue
            header = rel if rel.endswith(".h") else rel[:-4] + ".h"
            deps = inc.dependents(header) if header in inc.users else set()
            if rel.endswith(".h") and len(deps) >= shared_min:
                plan.full.append((path, f"общий заголовок: от него зависят {len(deps)} из {len(inc.sources)} исходников"))
                continue
            spaces = namespaces(read(os.path.join(SRC, rel))) or {rel.split("/")[0]}
            for user in inc.users.get(header, ()):
                spaces |= namespaces(read(os.path.join(SRC, user)))
            spaces -= {"std", "detail"}
            picked = tests.touching(spaces, path)
            game = {t for t in picked if tests.binary[t] == "game"}
            plan.game |= game
            plan.build_game = True
            note = f"подсистема {', '.join(sorted(spaces))}: проверок игры {len(game)}"
            if boundary.classify(rel) == "engine":
                plan.all_engine = plan.build_engine = True
                note += ", движок — все его проверки"
            plan.notes.append((path, note))
        elif DOCS.search(path):
            plan.notes.append((path, "документы: статические проверки"))
        elif CONTENT.search(path):
            plan.all_game = plan.build_game = True
            plan.notes.append((path, "контент: все проверки игры"))
        elif STATIC_SCRIPT.search(path):
            plan.notes.append((path, "статическая проверка: она сама"))
        elif path in GAME_TESTS_ALL:
            plan.all_game = plan.build_game = True
            plan.notes.append((path, "общее для проверок игры: все проверки игры"))
        elif path in ALL_TESTS:
            plan.all_game = plan.all_engine = plan.build_game = plan.build_engine = True
            plan.notes.append((path, "общее для всех проверок: все проверки игры и движка"))
        elif TEST_FILE.search(path):
            own = {t for t, home in tests.home.items() if home == path}
            if path.endswith("engine_tests.cpp"):
                plan.all_engine = plan.build_engine = True
                plan.notes.append((path, "проверки движка: все"))
            else:
                plan.game |= own
                plan.build_game = True
                plan.notes.append((path, f"файл проверок: его проверки, {len(own)}"))
        else:
            plan.full.append((path, "неизвестно, к чему относится"))
    return plan


def show(plan, base_name, count):
    print(f"Изменения от {base_name}: файлов {count}")
    for path, why in plan.full:
        print(f"  {path} — полный прогон: {why}")
    for path, why in plan.notes:
        print(f"  {path} — {why}")
    if plan.full:
        reasons = sorted({why.split(":")[0] for _, why in plan.full})
        print(f"Выбор: полный прогон ({'; '.join(reasons)})")
        return
    print("Выбор: проверки по изменениям")
    print("  статические проверки: все")
    if plan.build_game or plan.build_engine:
        parts = [p for p, on in (("игра", plan.build_game), ("движок", plan.build_engine)) if on]
        print(f"  сборка: {', '.join(parts)} (quick.sh, только изменённое и зависимое)")
    if plan.all_game:
        print("  проверки игры: все")
    elif plan.game:
        names = sorted(plan.game)
        print(f"  проверки игры: {len(names)} — {', '.join(names)}")
    if plan.all_engine:
        print("  проверки движка: все")


# -------------------------------------------------------------- запуск

def step(title, cmd):
    print(f"==> {title}...", flush=True)
    code = subprocess.run(cmd, cwd=PROJ).returncode
    if code != 0:
        print(f"✗ {title}: код {code}")
        sys.exit(1)


def run(plan):
    hc = os.path.join(PROJ, "tools", "hostcheck")
    if plan.full:
        sys.stdout.flush()
        os.execv(os.path.join(hc, "run.sh"), [os.path.join(hc, "run.sh")])
    for title, args in STATIC:
        step(title, [sys.executable, os.path.join(hc, args[0]), *args[1:]])
    quick = os.path.join(hc, "quick.sh")
    if plan.build_engine:
        step("Движок: сборка и проверки", [quick, "--engine"] if plan.all_engine else [quick, "--engine", "--build"])
    if plan.all_game:
        step("Игра: сборка и все проверки", [quick])
    elif plan.game:
        step(f"Игра: сборка и проверки по изменениям ({len(plan.game)})", [quick, *sorted(plan.game)])
    elif plan.build_game:
        step("Игра: сборка", [quick, "--build"])
    print("✓ Проверки по изменениям пройдены (полного прогона они не заменяют"
          " перед вливанием, CLAUDE.md, «Когда полный hostcheck»)")


def self_check():
    tests, inc = Tests(), Includes()
    problems = []
    lost = sorted(t for t in tests.binary if t not in tests.home)
    if lost:
        problems.append("не найдено тело проверок из RUN: " + ", ".join(lost))
    # (файл, нужен ли полный прогон)
    samples = [
        (SRC_PREFIX + "core/types.h", True),
        (SRC_PREFIX + "save/save_slot.cpp", True),
        (SRC_PREFIX + "vk/vk_context.cpp", True),
        (SRC_PREFIX + "platform/assets.h", True),
        ("app/src/main/cpp/CMakeLists.txt", True),
        (".github/workflows/build.yml", True),
        ("tools/hostcheck/run.sh", True),
        ("неизвестно/файл.txt", True),
        ("docs/PROCESS.md", False),
        (SRC_PREFIX + "audio/music.cpp", False),
    ]
    for path, full in samples:
        plan = choose([(path, "M")], inc, tests)
        if bool(plan.full) != full:
            problems.append(f"{path}: ждали {'полный прогон' if full else 'выборочный'}, вышло иначе")
    plan = choose([(SRC_PREFIX + "audio/music.cpp", "M")], inc, tests)
    if not plan.game:
        problems.append("audio/music.cpp: не выбрано ни одной проверки игры")
    if problems:
        for p in problems:
            print(f"✗ Выбор проверок: {p}")
        return 1
    print(f"✓ Выбор проверок: разобрано проверок {len(tests.home)} из {len(tests.binary)},"
          f" правил проверено {len(samples)}")
    return 0


def main():
    args = sys.argv[1:]
    if args == ["--self-check"]:
        return self_check()
    ref, plan_only, files = None, False, None
    while args:
        a = args.pop(0)
        if a == "--base" and args:
            ref = args.pop(0)
        elif a == "--plan":
            plan_only = True
        elif a == "--files":
            files, args = args, []
        else:
            print(f"affected: неизвестный ключ {a} (есть --base REF, --plan, --files Ф…, --self-check)")
            return 2

    if files is not None:
        paths, base_name = [(f, "M" if os.path.exists(os.path.join(PROJ, f)) else "D") for f in files], "списка"
    else:
        sha, base_name = base_commit(ref)
        if not sha:
            print(f"affected: не найдена база {base_name} — полный прогон")
            paths = [("?", "M")]
        else:
            base_name = f"{base_name} ({sha[:7]})"
            paths = changes(sha)
    if not paths:
        print(f"Изменений от {base_name} нет — проверять нечего")
        return 0

    plan = choose(paths, Includes(), Tests())
    show(plan, base_name, len(paths))
    if not plan_only:
        run(plan)
    return 0


if __name__ == "__main__":
    sys.exit(main())
