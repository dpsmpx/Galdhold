#!/usr/bin/env python3
"""hostcheck по изменениям: только то, что задели изменённые файлы.

    ./tools/hostcheck/run.sh --affected   — так его зовут: dpv run affected
                                            → hostcheck.sh --affected
    python3 tools/hostcheck/affected.py [--base REF] [--plan] [--files Ф…]
    python3 tools/hostcheck/affected.py --self-check

    --base REF  — от чего считать изменения; по умолчанию — от начала
                  задачи, если оно записано (scope_check.py start), иначе
                  от общего предка с origin/main (иначе с main)
    --plan      — только напечатать выбор, ничего не запускать
    --files Ф…  — взять эти файлы вместо изменений в Git
    --self-check — проверить сам выбор: каждая проверка из RUN найдена в
                  файлах проверок (иначе её не выберет никто), правила
                  полного прогона на месте; это команда профиля DP Verify
                  project.affected-selfcheck (DECISIONS.md, Р21)

Изменения — коммиты ветки от общего предка, правки рабочего дерева и
новые файлы. Под DP Verify (run.sh --affected → dpv run affected,
делегирование) — его список: файл из DPV_CHANGED (путь на строку), а
без него — его база DPV_BASE; так выбор DP Verify и выбор здесь
считают одни и те же изменения (в том числе с dpv … --files и --base). Каждый файл относится к подсистеме, подсистема — к
проверкам:

- полный прогон (hostcheck.sh) — случаи из «Когда проверки»
  (CLAUDE.md): сборка и CI, CMake, проверочная сборка hostcheck, ядро,
  сохранения, состояние мира, Vulkan, рендер и шейдеры, платформа и
  точка входа, общий заголовок, новый или удалённый исходник, а также
  всё, что не узнано;
- документы — статические проверки;
- контент TOML, общие файлы проверок — все проверки игры;
- исходник с вызовами Vulkan вне vk/ и render/ (интерфейс) — полный
  прогон, как сам рендер;
- исходник подсистемы — сборка (quick.sh --strict: предупреждения —
  ошибка, как в hostcheck; пересобирает всё, что от файла зависит, и
  инструменты) и проверки, которые касаются подсистемы: в их теле (и в
  теле вызванных ими помощников) есть её пространство имён или путь к
  файлу. Подсистема — пространства имён самого файла и всех, кто
  зависит от его заголовка, прямо или через другие заголовки:
  поведение меняется и у вызывающих. Пространство имён, которое
  готовит main() программы проверок (content), — все её проверки;
- любой другой файл (документ, контент, правовые тексты) — ещё и
  проверки, в чьём теле есть путь к нему или к его каталогу: путь
  сравнивается по началу сегмента, ("/" + файл).find("/" + строка);
- файл проверок — проверки, которые в нём определены;
- задет движок (карта check_engine_boundary.py) — hostcheck.sh --engine:
  движок без игры, его проверки и полигон (~2 мин).

Проверка — пара (программа, имя): одно имя бывает и в игре, и в движке.
Изменения задачи — от начала задачи, но без того, что принёс влитый
после начала main (scope_check.task_changes).

Класс задачи (docs/PROCESS.md, «Классы задач») — по тем же
изменениям, первой строкой выбора: рискованная — рискованная правка из
«Когда проверки» (RISKY); системная — задет движок, подсистем
(каталогов исходников и контента, без таблиц строк) три и больше,
изменены решения и правила или полный прогон по осторожности (полигон,
неузнанный файл); иначе обычная.

Статические проверки hostcheck.sh (~5 с) идут всегда, в его порядке, и
первый сбой останавливает прогон. Общие и дешёвые проверки (граница
движка, уведомления, секреты, картинки, готовность в README,
самопроверки выбора и поиска) до этого прогнал DP Verify (Р21).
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
    (r"^tools/(deps\.sh$|patches/)", "сборка и CI: зависимости"),
    (r"^tools/hostcheck/(run\.sh|hostcheck\.sh|quick\.sh|sanitize\.(sh|ignore)$|brief\.py|affected\.py|scope_check\.py|stubs\.c|include/|javastub/)",
     "сборка и CI: сам hostcheck"),
    (r"^tools/(dpv/|dpverify\.toml$|dpverify\.baseline\.json$)", "сборка и CI: DP Verify"),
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

# Вызовы и типы Vulkan в тексте без комментариев и строк: такой файл
# вне vk/ и render/ (интерфейс рисует сам) — тот же риск, что рендер.
VULKAN = re.compile(r"\bvk[A-Z]\w*\s*\(|\bVk[A-Z]\w+\b|\bvk::\w+")
# Строка в теле проверки — путь, если в ней есть «/» или она кончается
# расширением файла.
PATH_STRING = re.compile(r"/|\.(cpp|h|md|toml|txt|py|sh|json|glsl|vert|frag|cfg)$")

# Документы: им хватает статических проверок.
DOCS = re.compile(r"(^|/)[^/]+\.md$|^LICENSE(_ru)?$|^app/src/main/legal/")
CONTENT = re.compile(r"^app/src/main/data/")
STATIC_SCRIPT = re.compile(r"^tools/hostcheck/(check_[a-z_]+|find_unused|lookup)\.py$")
TEST_FILE = re.compile(r"^tools/hostcheck/(tests_[a-z_]+\.cpp|engine_tests\.cpp)$")
GAME_TESTS_ALL = {"tools/hostcheck/tests_main.cpp", "tools/hostcheck/tests_common.h"}
ALL_TESTS = {"tools/hostcheck/check.h"}
# Решения и правила: задача, которая их меняет, — системная.
RULES = {"CLAUDE.md", "docs/direction/DECISIONS.md", "docs/direction/DECISIONS_HISTORY.md"}
# Таблицы строк идут с любой видимой правкой: подсистемой для класса
# задачи они не считаются.
STRINGS = re.compile(r"^app/src/main/data/content/lang/")
# Подсистем столько и больше — задача системная (docs/PROCESS.md,
# «Классы задач»).
SYSTEM_AREAS = 3
# Причины полного прогона, которые CLAUDE.md («Когда проверки»)
# называет рискованными правками: сборка и CI (с самим hostcheck и
# составом исходников), общие заголовки, ядро, сохранения, состояние
# мира, Vulkan и шейдеры, платформа. Остальные (полигон, неузнанный
# файл) — полный прогон по осторожности, а задача — системная: правила
# «проверяющий после рискованной» они не включают.
RISKY = {"сборка и CI", "состав сборки", "общий заголовок", "ядро", "сохранение и загрузка",
         "состояние мира", "Vulkan и рендер", "шейдеры", "платформенный слой"}
DOCS_ONLY = "одни документы"

# Статические проверки hostcheck.sh — те же и в том же порядке.
STATIC = [
    ("Вершинные форматы", ["check_shaders.py"]),
    ("Недостающие #include", ["check_includes.py"]),
    ("Дескрипторы конвейеров", ["check_bindings.py"]),
    ("Таблицы строк", ["check_localization.py"]),
    ("Обход граней", ["check_winding.py"]),
    ("Уровни Android API", ["check_android_api.py"]),
    ("Версия игры", ["check_version.py"]),
    ("Один мир: генератор без libm и fast-math", ["check_det_fp.py"]),
    ("Мёртвый код", ["find_unused.py", "--strict"]),
]
# Статические проверки, которые гоняет DP Verify (команды профиля
# tools/dpverify.toml, Р21): до hostcheck.sh, при любом уровне.
DPV_STATIC = [
    ["check_engine_boundary.py"],
    ["check_notices.py"],
    ["check_progress.py"],
    ["affected.py", "--self-check"],
    ["lookup.py", "--self-check"],
    ["scope_check.py", "--self-check"],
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
    """[(путь, статус)] — от base до рабочего дерева и новые файлы, без
    того, что принёс влитый после base main (scope_check.task_changes)."""
    keep = scope_check.task_changes(base)
    out = {}
    for line in (git("diff", "--name-status", "--no-renames", base) or "").splitlines():
        status, _, path = line.partition("\t")
        if path in keep:
            out[path] = status[:1]
    for path in (git("ls-files", "--others", "--exclude-standard") or "").splitlines():
        out[path] = "A"
    return sorted(out.items())


def file_status(path):
    """A, D или M для файла из --files: новый (Git его не знает), удалённый
    или изменённый."""
    if not os.path.exists(os.path.join(PROJ, path)):
        return "D"
    known = git("ls-files", "--error-unmatch", "--", path)
    return "M" if known else "A"


def path_hit(path, strings):
    """Есть ли среди строк путь к файлу или к его каталогу — по началу
    сегмента: ("/" + путь).find("/" + строка)."""
    full = "/" + path
    for s in strings:
        s = s[2:] if s.startswith("./") else s
        if s and ("/" + s) in full:
            return True
    return False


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

    def dependents_all(self, header):
        """Все файлы — заголовки и исходники, — которые зависят от
        заголовка прямо или через другие."""
        seen, todo = set(), [header]
        while todo:
            for u in self.users.get(todo.pop(), ()):
                if u not in seen:
                    seen.add(u)
                    todo.append(u)
        return seen

    def dependents(self, header):
        """Исходники .cpp, которые зависят от заголовка прямо или через другие."""
        return {f for f in self.dependents_all(header) if f.endswith(".cpp")}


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


SIGNATURE = re.compile(r"([A-Za-z_]\w*)\s*\([^{};()]*(?:\([^{};()]*\)[^{};()]*)*\)\s*(const\s*)?(noexcept\s*)?(->\s*[\w:<>&*\s]+)?$")
ATTRIBUTES = re.compile(r"\[\[.*?\]\]|__attribute__\s*\(\(.*?\)\)", re.S)


def signature_name(head):
    """Имя функции из заголовка перед «{»: слово перед последней
    скобочной группой; [[…]] и __attribute__((…)) — не имена."""
    head = ATTRIBUTES.sub(" ", head).strip()
    m = SIGNATURE.search(head)
    return m.group(1) if m else None


# Разбор функций и типов — один на affected.py и lookup.py (поиск по
# коду): эвристика по тексту без комментариев и строк (blank) — скобки,
# заголовки перед «{», ключевые слова. Не компилятор.
KEYWORDS = {"if", "for", "while", "switch", "return", "sizeof", "alignof", "decltype",
            "catch", "new", "delete", "throw", "case", "else", "do", "static_assert",
            "co_return", "co_await", "co_yield", "typeid", "noexcept", "requires",
            "using", "typedef", "namespace", "goto", "operator", "template"}
TYPE_HEAD = re.compile(r"^\s*(?:template\s*<[^{};]*>\s*)?(?:typedef\s+)?"
                       r"(struct|class|enum\s+class|enum\s+struct|enum|union)\b"
                       r"(?:\s+(?:\[\[.*?\]\]|alignas\s*\([^)]*\)))*\s*([A-Za-z_]\w*)?")
# Спецификаторы доступа перед заголовком: «private: struct Slot {».
ACCESS = re.compile(r"^\s*(?:(?:public|private|protected)\s*:(?!:)\s*)+")
# Конец списка инициализации конструктора: «) : член(…)» — имя функции
# до двоеточия.
CTOR_INIT = re.compile(r"\)\s*(?:(?:const|noexcept|override|final)\b\s*)*:(?!:)")
# После «)» заголовка функции: квалификаторы и тип после «->».
AFTER_PARAMS = re.compile(r"\s*(?:(?:const|noexcept|override|final|volatile|mutable)\b\s*|&&?\s*"
                          r"|->\s*[\w:<>,\s*&]+?(?=[;={]))*")
SIG_END = re.compile(r"\)" + AFTER_PARAMS.pattern + r"$")


def close_paren(code, i):
    """Индекс «)», парной к «(» в i; -1, если пары нет."""
    depth = 0
    for j in range(i, len(code)):
        if code[j] == "(":
            depth += 1
        elif code[j] == ")":
            depth -= 1
            if depth == 0:
                return j
    return -1


def name_in_head(code, seg, sig_end, name):
    """(позиция имени, полное имя с классом) в заголовке code[seg:sig_end]:
    имя, чья «(» закрывается последней «)» заголовка."""
    last = code.rfind(")", seg, sig_end)
    for m in re.finditer(r"((?:[A-Za-z_]\w*\s*::\s*)*)(~?)\b(" + re.escape(name) + r")\s*\(", code[seg:sig_end]):
        if close_paren(code, seg + m.end() - 1) == last:
            return seg + m.start(3), re.sub(r"\s+", "", m.group(1)) + m.group(2) + name
    return None, name


class Parsed:
    """Разбор файла: тела функций, типы и пространства имён — участками."""

    def __init__(self, path, text=None):
        self.path = path
        self.text = read(os.path.join(PROJ, path)) if text is None else text
        self.code = blank(self.text)
        self.funcs = []    # (начало «{», конец «}», полное имя, простое имя, позиция имени)
        self.types = []    # (начало «{», конец «}», полное имя)
        self.ns = []       # (начало, конец, имя)
        self._parse()

    def _parse(self):
        code = self.code
        stack = []   # (вид, начало, данные): ns, type, func, block
        seg = 0

        def scope():
            return [d for k, _, d in stack if k in ("ns", "type") and d]

        for i, c in enumerate(code):
            if c == "{":
                if stack and stack[-1][0] in ("func", "block"):
                    stack.append(("block", i, None))
                    continue
                head = code[seg:i]
                m = re.match(r"\s*(?:inline\s+)?namespace\s*([\w:]*)\s*$", head)
                if m or re.search(r'extern\s+"C"\s*$', self.text[seg:i]):
                    stack.append(("ns", i, (m.group(1) if m else "") or None))
                    seg = i + 1
                    continue
                t = TYPE_HEAD.match(ACCESS.sub("", head))
                if t and not SIG_END.search(head):
                    stack.append(("type", i, t.group(2)))
                    seg = i + 1
                    continue
                cut = CTOR_INIT.search(head)
                if cut:
                    tail = head[cut.end():]
                    if re.search(r"[\w>]\s*$", tail):
                        stack.append(("block", i, None))   # «член{…}» в списке инициализации
                        continue
                    sig_end = seg + cut.start() + 1
                elif SIG_END.search(head):
                    sig_end = seg + len(head.rstrip())
                else:
                    stack.append(("block", i, None))
                    continue
                name = signature_name(code[seg:sig_end])
                if not name or name in KEYWORDS:
                    stack.append(("block", i, None))
                    continue
                at, qual = name_in_head(code, seg, sig_end, name)
                full = "::".join(scope() + [qual])
                stack.append(("func", i, (full, name, at)))
            elif c == "}" and stack:
                kind, start, data = stack.pop()
                if kind == "func":
                    self.funcs.append((start, i, data[0], data[1], data[2]))
                elif kind == "type":
                    self.types.append((start, i, "::".join(scope() + [data]) if data else None))
                elif kind == "ns" and data:
                    self.ns.append((start, i, data))
                if kind != "block":
                    seg = i + 1
            elif c == ";" and (not stack or stack[-1][0] in ("ns", "type")):
                seg = i + 1

    def func_at(self, pos):
        """Самая внутренняя функция, в теле которой pos."""
        best = None
        for start, end, full, _, _ in self.funcs:
            if start < pos < end and (best is None or start > best[0]):
                best = (start, full)
        return best[1] if best else None

    def type_at(self, pos):
        best = None
        for start, end, full in self.types:
            if start < pos < end and (best is None or start > best[0]):
                best = (start, end, full)
        return best

    def scope_at(self, pos):
        names = [n for s, e, n in sorted(self.ns) if s < pos < e]
        t = self.type_at(pos)
        return names + ([t[2].split("::")[-1]] if t and t[2] else [])


def functions(text):
    """{имя: [(код без строк, исходный текст)]} — функции вне типов (тела
    с «{» по «}»): проверки и их помощники. Разбор — Parsed; методы
    внутри классов и структур (UiRig::frame) помощниками не считаются."""
    p = Parsed("", text)
    found = {}
    for start, end, _, name, _ in p.funcs:
        if p.type_at(start) is None:
            found.setdefault(name, []).append((p.code[start:end + 1], text[start:end + 1]))
    return found


class Tests:
    """Проверки логики: что каждая задевает — с помощниками, которых зовёт.

    Проверка — пара (программа, имя): «game» или «engine», одно имя
    бывает в обеих (testStableIds)."""

    PROGRAMS = (("game", "tests_main.cpp"), ("engine", "engine_tests.cpp"))

    def __init__(self):
        hc = os.path.join(PROJ, "tools", "hostcheck")
        self.binary = {}    # (программа, имя) -> программа
        self.runs = 0       # строк RUN в обеих программах
        for prog, f in self.PROGRAMS:
            names = re.findall(r"^\s*RUN\((\w+)\)", read(os.path.join(hc, f)), re.M)
            self.runs += len(names)
            self.binary.update({(prog, t): prog for t in names})
        self.home = {}      # проверка -> файл, где определена
        self.ns = {}        # проверка -> пространства имён в теле с помощниками
        self.paths = {}     # проверка -> строки-пути в теле с помощниками
        self.words = {}     # проверка -> имена в теле с помощниками (lookup.py)
        # Что готовит main() программы проверок (content::registerAll):
        # правка этого задевает все её проверки.
        self.main_ns = {prog: set() for prog, _ in self.PROGRAMS}

        common = functions(read(os.path.join(hc, "tests_common.h")))
        files = sorted(f for f in os.listdir(hc) if re.match(r"tests_\w+\.cpp$|engine_tests\.cpp$", f))
        for f in files:
            prog = "engine" if f == "engine_tests.cpp" else "game"
            own = functions(read(os.path.join(hc, f)))
            pool = dict(common) if prog == "game" else {}
            pool.update(own)
            info = {}
            for fname, bodies in pool.items():
                code = " ".join(b[0] for b in bodies)
                raw = " ".join(b[1] for b in bodies)
                info[fname] = (
                    set(re.findall(r"\b([A-Za-z_]\w*)\s*::", code)),
                    {x for x in re.findall(r'"([^"\n]+)"', raw) if PATH_STRING.search(x)},
                    set(re.findall(r"\b([A-Za-z_]\w*)\s*\(", code)) & set(pool) - {fname},
                    set(re.findall(r"\b[A-Za-z_]\w*", code)),
                )

            def closure(root):
                ns, paths, words, seen, todo = set(), set(), set(), {root}, [root]
                while todo:
                    n_, p_, calls, w_ = info[todo.pop()]
                    ns |= n_
                    paths |= p_
                    words |= w_
                    for c in calls - seen:
                        seen.add(c)
                        todo.append(c)
                return ns, paths, words

            if "main" in own and f == dict(self.PROGRAMS)[prog]:
                self.main_ns[prog] = closure("main")[0] - {"std"}
            for t in own:
                key = (prog, t)
                if key not in self.binary:
                    continue
                self.home[key] = "tools/hostcheck/" + f
                self.ns[key], self.paths[key], self.words[key] = closure(t)

    def touching(self, spaces, path):
        """Проверки, которые касаются пространств имён или пути."""
        return {t for t, ns in self.ns.items()
                if ns & spaces or path_hit(path, self.paths[t])}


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
        self.engine_full = False   # задет движок: hostcheck.sh --engine
        self.areas = set()        # задетые подсистемы — для класса задачи
        self.code = False         # задето не только документами
        self.rules = []           # изменённые решения и правила

    def take(self, picked):
        """Выбранные проверки: игры — по именам; задета хоть одна проверка
        движка — все его проверки (они идут секунды)."""
        game = {name for prog, name in picked if prog == "game"}
        self.game |= game
        if game:
            self.build_game = True
        if any(prog == "engine" for prog, _ in picked):
            self.all_engine = self.build_engine = True
        return game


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
            text = read(os.path.join(SRC, rel))
            if VULKAN.search(blank(text)):
                plan.full.append((path, "Vulkan и рендер: вызовы Vulkan вне vk/ и render/"))
                continue
            header = rel if rel.endswith(".h") else rel[:-4] + ".h"
            users = inc.dependents_all(header) if header in inc.users else set()
            deps = {f for f in users if f.endswith(".cpp")}
            if rel.endswith(".h") and len(deps) >= shared_min:
                plan.full.append((path, f"общий заголовок: от него зависят {len(deps)} из {len(inc.sources)} исходников"))
                continue
            if "/" in rel:
                plan.areas.add(rel.split("/")[0])
            plan.code = True
            spaces = namespaces(text) or {rel.split("/")[0]}
            for user in users:
                spaces |= namespaces(read(os.path.join(SRC, user)))
            spaces -= {"std", "detail"}
            game = plan.take(tests.touching(spaces, path))
            plan.build_game = True
            note = f"подсистема {', '.join(sorted(spaces))}: проверок игры {len(game)}"
            for prog, what in (("game", "игры"), ("engine", "движка")):
                if spaces & tests.main_ns[prog]:
                    if prog == "game":
                        plan.all_game = True
                    else:
                        plan.all_engine = plan.build_engine = True
                    note += f", main() проверок {what} готовит {', '.join(sorted(spaces & tests.main_ns[prog]))} — все"
            if boundary.classify(rel) == "engine":
                plan.all_engine = plan.build_engine = plan.engine_full = True
                note += ", движок — hostcheck.sh --engine"
            plan.notes.append((path, note))
        elif DOCS.search(path):
            if path in RULES:
                plan.rules.append(path)
            game = plan.take(tests.touching(set(), path))
            plan.notes.append((path, "документы: статические проверки" +
                               (f" и проверки с путём к нему, {len(game)}" if game else "")))
        elif CONTENT.search(path):
            plan.code = True
            if not STRINGS.search(path):
                plan.areas.add("контент")
            plan.all_game = plan.build_game = True
            plan.notes.append((path, "контент: все проверки игры"))
        elif STATIC_SCRIPT.search(path):
            plan.code = True
            game = plan.take(tests.touching(set(), path))
            plan.notes.append((path, "статическая проверка: она сама" +
                               (f" и проверки с путём к ней, {len(game)}" if game else "")))
        elif path in GAME_TESTS_ALL:
            plan.code = True
            plan.all_game = plan.build_game = True
            plan.notes.append((path, "общее для проверок игры: все проверки игры"))
        elif path in ALL_TESTS:
            plan.code = True
            plan.all_game = plan.all_engine = plan.build_game = plan.build_engine = True
            plan.notes.append((path, "общее для всех проверок: все проверки игры и движка"))
        elif TEST_FILE.search(path):
            plan.code = True
            own = {name for (prog, name), home in tests.home.items() if home == path}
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


def task_class(plan):
    """Класс задачи по её изменениям (docs/PROCESS.md, «Классы задач»):
    (класс, причина). Нижняя граница: задача, которая по постановке
    заденет больше, — того класса, что выше."""
    kinds = {why.split(":")[0] for _, why in plan.full}
    if kinds & RISKY:
        return "рискованная", "; ".join(sorted(kinds & RISKY))
    why = []
    if kinds:
        why.append("полный прогон по осторожности: " + "; ".join(sorted(kinds)))
    if plan.engine_full:
        why.append("движок")
    if len(plan.areas) >= SYSTEM_AREAS:
        why.append(f"подсистем {len(plan.areas)}: {', '.join(sorted(plan.areas))}")
    if plan.rules:
        why.append("решения и правила: " + ", ".join(plan.rules))
    if why:
        return "системная", "; ".join(why)
    if plan.areas:
        return "обычная", "задето: " + ", ".join(sorted(plan.areas))
    return "обычная", DOCS_ONLY if not plan.code else "без подсистем: строки, проверки, инструменты"


CLASS_DUTY = {
    "обычная": "целевая проверка; полный hostcheck — раз в пять задач",
    "системная": "целевая проверка всех задетых подсистем; полный hostcheck — раз в пять задач",
    "рискованная": "полный hostcheck сразу и проверяющий после задачи",
}


def class_duty(cls, why):
    if why == DOCS_ONLY:
        return "целевая проверка; задача с одними документами в счёт пяти не идёт"
    return CLASS_DUTY[cls]


def show(plan, base_name, count):
    print(f"Изменения от {base_name}: файлов {count}")
    for path, why in plan.full:
        print(f"  {path} — полный прогон: {why}")
    for path, why in plan.notes:
        print(f"  {path} — {why}")
    cls, why = task_class(plan)
    print(f"Класс задачи: {cls} ({why}) — {class_duty(cls, why)}")
    if plan.full:
        reasons = sorted({why.split(":")[0] for _, why in plan.full})
        print(f"Выбор: полный прогон ({'; '.join(reasons)})")
        return
    print("Выбор: проверки по изменениям")
    print("  статические проверки: все")
    if plan.build_game:
        print("  сборка: игра и инструменты (quick.sh --strict: только изменённое и"
              " зависимое, предупреждения — ошибка)")
    if plan.all_game:
        print("  проверки игры: все")
    elif plan.game:
        names = sorted(plan.game)
        print(f"  проверки игры: {len(names)} — {', '.join(names)}")
    if plan.engine_full:
        print("  движок: hostcheck.sh --engine — без игры, все его проверки, полигон")
    elif plan.all_engine:
        print("  проверки движка: все")
    elif plan.build_engine:
        print("  движок: сборка")
    if plan.all_game or plan.game or plan.engine_full or plan.all_engine:
        print("  те же проверки — ещё и под ASan и UBSan (quick.sh --sanitize, sanitize.sh)")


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
        os.execv(os.path.join(hc, "hostcheck.sh"), [os.path.join(hc, "hostcheck.sh")])
    for title, args in STATIC:
        step(title, [sys.executable, os.path.join(hc, args[0]), *args[1:]])
    quick = [os.path.join(hc, "quick.sh"), "--strict"]
    if plan.engine_full:
        # Движок задет — как hostcheck.sh для движка: сборка без игры,
        # его проверки и полигон.
        step("Движок: без игры, проверки и полигон (hostcheck.sh --engine)",
             [os.path.join(hc, "hostcheck.sh"), "--engine"])
    elif plan.build_engine:
        step("Движок: сборка и проверки", [*quick, "--engine"] if plan.all_engine else [*quick, "--engine", "--build"])
        if plan.all_engine:
            # hostcheck.sh --engine гоняет их под санитайзерами сам.
            step("Движок: проверки под ASan и UBSan", [*quick, "--sanitize", "--engine"])
    if plan.all_game:
        step("Игра: сборка и все проверки", quick)
        step("Игра: все проверки под ASan и UBSan", [*quick, "--sanitize"])
    elif plan.game:
        names = sorted(plan.game)
        step(f"Игра: сборка и проверки по изменениям ({len(names)})", [*quick, *names])
        step(f"Игра: те же проверки под ASan и UBSan ({len(names)})", [*quick, "--sanitize", *names])
    elif plan.build_game:
        step("Игра: сборка", [*quick, "--build"])
    if plan.build_game:
        step("Инструменты: сборка", [*quick, "--tools"])
    print("✓ Проверки по изменениям пройдены (полного прогона они не заменяют"
          " перед вливанием, CLAUDE.md, «Когда проверки»)")


def self_check():
    tests, inc = Tests(), Includes()
    problems = []
    lost = sorted(f"{p}:{t}" for p, t in tests.binary if (p, t) not in tests.home)
    if lost:
        problems.append("не найдено тело проверок из RUN: " + ", ".join(lost))
    if len(tests.binary) != tests.runs:
        problems.append(f"строк RUN {tests.runs}, а разных проверок {len(tests.binary)}:"
                        " имя повторено в одной программе")
    # Каждая проверка из RUN — определение в начале строки файла проверок:
    # разбор функций не потерял и не выдумал ни одной.
    hc = os.path.join(PROJ, "tools", "hostcheck")
    for (prog, name), home in tests.home.items():
        if not re.search(r"^[\w:<>\s*&]*\b" + name + r"\s*\(", read(os.path.join(PROJ, home)), re.M):
            problems.append(f"{prog}:{name}: в {home} нет определения в начале строки")
    # Список статических проверок — тот же, что зовёт hostcheck.sh, в
    # том же порядке и с теми же ключами.
    hostcheck_sh = read(os.path.join(hc, "hostcheck.sh"))
    called = [[f, *a.split()] for f, a in re.findall(
        r'^if ! python3 "\$PROJ/tools/hostcheck/([a-z_]+\.py)"((?: --[\w-]+)*); then', hostcheck_sh, re.M)]
    mine = [args for _, args in STATIC]
    if called != mine:
        problems.append("статические проверки расходятся с hostcheck.sh: там "
                        + ", ".join(" ".join(c) for c in called) + "; здесь "
                        + ", ".join(" ".join(m) for m in mine))
    # Остальные статические — команды профиля DP Verify, в том же
    # порядке и с теми же ключами: ни одна не потерялась при переносе.
    profile = read(os.path.join(PROJ, "tools", "dpverify.toml"))
    in_profile = [[f, *re.findall(r'"(--[\w-]+)"', a)] for f, a in re.findall(
        r'^run = \["python3", "tools/hostcheck/([a-z_]+\.py)"((?:, "--[\w-]+")*)\]$', profile, re.M)]
    if in_profile != DPV_STATIC:
        problems.append("статические проверки DP Verify расходятся с tools/dpverify.toml: там "
                        + ", ".join(" ".join(c) for c in in_profile) + "; здесь "
                        + ", ".join(" ".join(m) for m in DPV_STATIC))
    if "content" not in tests.main_ns["game"]:
        problems.append("main() проверок игры: не найдено, что он готовит (content)")
    # (файл, нужен ли полный прогон)
    samples = [
        (SRC_PREFIX + "core/types.h", True),
        (SRC_PREFIX + "save/save_slot.cpp", True),
        (SRC_PREFIX + "vk/vk_context.cpp", True),
        (SRC_PREFIX + "platform/assets.h", True),
        ("app/src/main/cpp/CMakeLists.txt", True),
        (".github/workflows/build.yml", True),
        ("tools/hostcheck/run.sh", True),
        ("tools/hostcheck/hostcheck.sh", True),
        ("tools/dpverify.toml", True),
        ("tools/patches/tomlplusplus-3.4.0.patch", True),
        ("неизвестно/файл.txt", True),
        ("docs/PROCESS.md", False),
        (SRC_PREFIX + "audio/music.cpp", False),
        # Настройки (settings.cfg) — не «сохранение и загрузка» из «Когда
        # полный hostcheck»: выборочно (решение автора 3 октября 2026).
        (SRC_PREFIX + "config/settings.cpp", False),
        (SRC_PREFIX + "ui/ui_renderer.cpp", True),
        (SRC_PREFIX + "ui/ui_context.h", True),
    ]
    for path, full in samples:
        plan = choose([(path, "M")], inc, tests)
        if bool(plan.full) != full:
            problems.append(f"{path}: ждали {'полный прогон' if full else 'выборочный'}, вышло иначе")
    plan = choose([(SRC_PREFIX + "audio/music.cpp", "M")], inc, tests)
    if not plan.game:
        problems.append("audio/music.cpp: не выбрано ни одной проверки игры")
    # Путь к документу и к каталогу — по началу сегмента.
    for path, want in (("docs/UI_DESIGN_SYSTEM.md", "testUiThemeMatchesItsDocument"),
                       ("app/src/main/legal/THIRD_PARTY_NOTICES.txt", "testLegalScreen")):
        plan = choose([(path, "M")], inc, tests)
        if want not in plan.game:
            problems.append(f"{path}: не выбрана {want}")
    plan = choose([(SRC_PREFIX + "content/content.cpp", "M")], inc, tests)
    if not plan.all_game and not plan.full:
        problems.append("content/: main() проверок игры его готовит — нужны все проверки игры")
    # Класс задачи: (файлы, класс).
    classes = [
        ([SRC_PREFIX + "config/settings.cpp"], "обычная"),
        ([SRC_PREFIX + "config/settings.cpp", SRC_PREFIX + "audio/music.cpp",
          "app/src/main/data/content/lang/ru.toml"], "обычная"),
        ([SRC_PREFIX + "config/settings.cpp", SRC_PREFIX + "audio/music.cpp",
          "app/src/main/data/content/items.toml"], "системная"),
        ([SRC_PREFIX + "i18n/dictionary.cpp"], "системная"),   # движок
        (["CLAUDE.md"], "системная"),
        (["docs/PROCESS.md"], "обычная"),
        ([SRC_PREFIX + "ui/ui_context.h"], "рискованная"),
        (["tools/hostcheck/run.sh"], "рискованная"),
        (["tools/hostcheck/hostcheck.sh"], "рискованная"),
        # Полный прогон по осторожности, но не рискованная правка из
        # CLAUDE.md: проверяющего после неё правило не требует.
        (["polygon/src/app.cpp"], "системная"),
        (["неизвестно/файл.txt"], "системная"),
    ]
    for files, want in classes:
        got = task_class(choose([(f, "M") for f in files], inc, tests))[0]
        if got != want:
            problems.append(f"класс задачи для {', '.join(files)}: ждали «{want}», вышло «{got}»")
    if task_class(choose([("docs/PROCESS.md", "M")], inc, tests))[1] != DOCS_ONLY:
        problems.append("docs/PROCESS.md: задача с одними документами не опознана")
    if problems:
        for p in problems:
            print(f"✗ Выбор проверок: {p}")
        return 1
    print(f"✓ Выбор проверок: разобрано проверок {len(tests.home)} из {len(tests.binary)}"
          f" (строк RUN {tests.runs}), правил проверено {len(samples)},"
          f" классов задач {len(classes)}")
    return 0


def dpv_changes():
    """Изменения, которые посчитал DP Verify при делегировании (F-10 его ТЗ):
    (файлы, None) из DPV_CHANGED, (None, база) из DPV_BASE или (None, None)."""
    listed = os.environ.get("DPV_CHANGED", "")
    if listed and os.path.isfile(listed):
        with open(listed, encoding="utf-8") as f:
            return [line.rstrip("\n") for line in f if line.strip()], None
    return None, os.environ.get("DPV_BASE") or None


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

    if files is None and ref is None:
        files, ref = dpv_changes()
    if files is not None:
        files = [f[2:] if f.startswith("./") else f for f in files]
        paths, base_name = [(f, file_status(f)) for f in files], "списка"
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
