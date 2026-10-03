#!/usr/bin/env python3
"""Поиск по коду: где символ, кто его зовёт, какие проверки его касаются
и последние изменения файла — кратким выводом.

    python3 tools/hostcheck/lookup.py <имя>      — символ (можно a::b::имя)
    python3 tools/hostcheck/lookup.py <файл>     — файл (путь от корня)
        --all        — списки целиком (иначе первые 8 и «ещё N»)
        --git N      — коммитов в истории (по умолчанию 5)
    python3 tools/hostcheck/lookup.py --self-check   — шаг hostcheck

Символ:
- где определён — функции, типы, псевдонимы, макросы, переменные и
  поля, значения перечислений; объявления без тела — отдельно;
- кто зовёт — каждое упоминание в теле функции: файл, строка и
  функция; упоминания вне функций (таблицы, инициализаторы) — счётом;
- проверки — в чьём теле (с вызванными помощниками) есть имя, и
  через вызывающих — в чьём есть имя функции, которая его зовёт; и что
  выбрал бы `run.sh --affected` по файлу определения;
- Git — последние коммиты файла определения, где число упоминаний
  имени менялось (git log -S).

Файл: что это (движок или игра, пространства имён, что определено), кто
включает заголовок (прямо и всего), что выбрал бы `run.sh --affected` и
последние коммиты файла.

Разбор — эвристика по тексту без комментариев и строк (affected.blank):
скобки, заголовки перед «{», ключевые слова. Он не заменяет компилятор:
перегрузки и одинаковые имена в разных классах — одним списком, с
полным именем у каждого места. Ищется в исходниках игры и движка,
полигона и инструментов (tools/), только в файлах Git и новых.
"""
import os
import re
import signal
import subprocess
import sys

HERE = os.path.dirname(os.path.realpath(__file__))
sys.path.insert(0, HERE)
import affected  # noqa: E402
import check_engine_boundary as boundary  # noqa: E402

PROJ = affected.PROJ
SRC_PREFIX = affected.SRC_PREFIX
# Где искать: исходники игры и движка, полигон, инструменты; заглушки
# системных заголовков hostcheck — не код проекта.
ROOTS = (SRC_PREFIX, "polygon/", "tools/")
SKIP = re.compile(r"^tools/hostcheck/(include|javastub)/")
SHOW = 8

KEYWORDS = {"if", "for", "while", "switch", "return", "sizeof", "alignof", "decltype",
            "catch", "new", "delete", "throw", "case", "else", "do", "static_assert",
            "co_return", "co_await", "co_yield", "typeid", "noexcept", "requires",
            "using", "typedef", "namespace", "goto", "operator", "template"}
TYPE_HEAD = re.compile(r"^\s*(?:template\s*<[^{};]*>\s*)?(?:typedef\s+)?"
                       r"(struct|class|enum\s+class|enum\s+struct|enum|union)\b"
                       r"(?:\s+(?:\[\[.*?\]\]|alignas\s*\([^)]*\)))*\s*([A-Za-z_]\w*)?")
# Спецификаторы доступа перед заголовком: «private: struct Slot {».
ACCESS = re.compile(r"^\s*(?:(?:public|private|protected)\s*:(?!:)\s*)+")
TYPE_WORD = re.compile(r"\b(?:struct|class|union|enum(?:\s+class|\s+struct)?)\s*$")
# Конец списка инициализации конструктора: «) : член(…)» — имя функции
# до двоеточия.
CTOR_INIT = re.compile(r"\)\s*(?:(?:const|noexcept|override|final)\b\s*)*:(?!:)")
# После «)» заголовка функции: квалификаторы и тип после «->».
AFTER_PARAMS = re.compile(r"\s*(?:(?:const|noexcept|override|final|volatile|mutable)\b\s*|&&?\s*"
                          r"|->\s*[\w:<>,\s*&]+?(?=[;={]))*")
SIG_END = re.compile(r"\)" + AFTER_PARAMS.pattern + r"$")


def git(*args):
    r = subprocess.run(["git", "-c", "core.quotePath=false", "-C", PROJ, *args],
                       capture_output=True, text=True)
    return r.stdout if r.returncode == 0 else ""


def code_files():
    files = set(git("ls-files", "--", "*.cpp", "*.h").splitlines())
    files |= set(git("ls-files", "--others", "--exclude-standard", "--", "*.cpp", "*.h").splitlines())
    return sorted(f for f in files if f.startswith(ROOTS) and not SKIP.match(f)
                  and os.path.exists(os.path.join(PROJ, f)))


def line_of(text, pos):
    return text.count("\n", 0, pos) + 1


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
        self.text = affected.read(os.path.join(PROJ, path)) if text is None else text
        self.code = affected.blank(self.text)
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
                name = affected.signature_name(code[seg:sig_end])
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


class Index:
    def __init__(self):
        self.files = code_files()
        self.texts = {f: affected.read(os.path.join(PROJ, f)) for f in self.files}
        self.parsed = {}

    def parse(self, f):
        if f not in self.parsed:
            self.parsed[f] = Parsed(f)
        return self.parsed[f]

    def find(self, name):
        """(определения, объявления, упоминания в функциях, вне функций):
        определения и объявления — [(файл, строка, вид, полное имя)],
        упоминания — [(файл, строка, функция)], вне функций — [(файл, строка)]."""
        word = re.compile(r"\b" + re.escape(name) + r"\b")
        defs, decls, calls, loose = [], [], [], []
        for f in self.files:
            text = self.texts[f]
            if name not in text:
                continue
            for m in re.finditer(r"^\s*#\s*define\s+" + re.escape(name) + r"\b", text, re.M):
                defs.append((f, line_of(text, m.end() - len(name)), "макрос", name))
            p = self.parse(f)
            code = p.code
            heads = set()
            for start, end, full, simple, at in p.funcs:
                if simple == name:
                    heads.add(at)
                    defs.append((f, line_of(text, at if at is not None else start), "функция", full))
            for start, end, full in p.types:
                if full and full.split("::")[-1] == name:
                    defs.append((f, line_of(text, start), "тип", full))
            for m in word.finditer(code):
                pos = m.start()
                if pos in heads:
                    continue
                line = line_of(text, pos)
                func = p.func_at(pos)
                if func is not None:
                    calls.append((f, line, func))
                    continue
                before = code[max(0, pos - 200):pos]
                rest = code[m.end():m.end() + 200]
                after = rest.lstrip()[:1]
                prev = re.search(r"([A-Za-z_]\w*|::|->|\S)\s*$", before)
                prev = prev.group(1) if prev else ""
                if rest.lstrip().startswith("::"):
                    loose.append((f, line))   # «Имя::член» — квалификатор
                    continue
                qual = "::".join(p.scope_at(pos) + [name])
                t = p.type_at(pos)
                if TYPE_WORD.search(before):
                    if after == ";":
                        decls.append((f, line, "объявление типа", qual))
                    continue   # заголовок типа (он уже в определениях) или «struct X*»
                if prev == "using" and after == "=" or \
                        re.search(r"\btypedef\b[^;{}]*$", before) and after == ";":
                    defs.append((f, line, "псевдоним", qual))
                    continue
                if t and re.search(r"\benum\b[^;{}]*$", code[max(0, t[0] - 200):t[0]]) \
                        and prev in ("{", ",") and after in (",", "=", "}"):
                    defs.append((f, line, "значение перечисления", qual))
                    continue
                declarator = (re.match(r"[A-Za-z_]\w*$", prev) and prev not in KEYWORDS) or prev in (">", "*", "&", "~")
                if declarator and after == "(":
                    j = close_paren(code, m.end() + rest.index("("))
                    tail = code[j + 1:j + 200] if j > 0 else ""
                    tail = tail[AFTER_PARAMS.match(tail).end():]
                    if tail[:1] in (";", "="):
                        decls.append((f, line, "объявление", qual))
                        continue
                if declarator and after in ("=", ";", "{", "[", ",", ":") and prev != "::":
                    defs.append((f, line, "поле" if t else "переменная", qual))
                    continue
                loose.append((f, line))
        return defs, decls, calls, loose


# ----------------------------------------------------------- вывод

def short(items, show_all, fmt):
    shown = items if show_all else items[:SHOW]
    for it in shown:
        print("  " + fmt(it))
    if len(items) > len(shown):
        print(f"  … ещё {len(items) - len(shown)} (--all — все)")


def names_line(title, names, show_all):
    names = sorted(names)
    shown = names if show_all else names[:SHOW]
    more = f" … ещё {len(names) - len(shown)}" if len(names) > len(shown) else ""
    print(f"  {title} {len(names)}" + (": " + ", ".join(shown) + more if names else ""))


def affected_line(paths, inc, tests):
    plan = affected.choose([(p, affected.file_status(p)) for p in paths], inc, tests)
    cls = affected.task_class(plan)[0]
    if plan.full:
        reasons = sorted({w.split(":")[0] for _, w in plan.full})
        print(f"  run.sh --affected: полный прогон ({'; '.join(reasons)}); класс — {cls}")
        return
    parts = []
    if plan.all_game:
        parts.append("все проверки игры")
    elif plan.game:
        parts.append(f"проверок игры {len(plan.game)}")
    if plan.engine_full:
        parts.append("run.sh --engine")
    elif plan.all_engine:
        parts.append("все проверки движка")
    print(f"  run.sh --affected: {', '.join(parts) or 'статические проверки'}; класс — {cls}")


def history(path, count, pickaxe=None):
    args = ["log", f"-n{count}", "--format=%h %ad %s", "--date=short"]
    if pickaxe:
        args.append("-S" + pickaxe)
    out = git(*args, "--", path).splitlines()
    total = git("rev-list", "--count", "HEAD", "--", path).strip() or "?"
    return out, total


def tests_for(tests, names):
    """Проверки, в чьём теле (с помощниками) есть хоть одно из имён."""
    return {t for t, words in tests.words.items() if words & names}


def show_symbol(query, show_all, commits):
    name = query.split("::")[-1]
    prefix = query[:-len(name)].rstrip(":")
    if not re.match(r"~?[A-Za-z_]\w*$", name):
        print(f"lookup: «{query}» — не имя C++ (нужно имя или ns::Класс::имя)")
        return 2
    name = name.lstrip("~")
    idx = Index()
    defs, decls, calls, loose = idx.find(name)
    if prefix:
        # Определения — по полному имени; упоминания — по простому: чей
        # это член, без компилятора не узнать.
        defs = [d for d in defs if d[3] == query or d[3].endswith("::" + query)]
        decls = [d for d in decls if d[3] == query or d[3].endswith("::" + query)]
    if not defs and not decls and not calls:
        print(f"{query}: не найдено в исходниках, полигоне и tools/")
        return 1
    print(f"{query} — определений {len(defs)}, объявлений {len(decls)}")
    short(defs, show_all, lambda d: f"{d[0]}:{d[1]}  {d[2]} {d[3]}")
    if decls:
        short(decls, show_all, lambda d: f"{d[0]}:{d[1]}  {d[2]} {d[3]}")
    funcs = sorted({c[2] for c in calls})
    files = sorted({c[0] for c in calls})
    print(f"Кто зовёт: мест {len(calls)} в функциях {len(funcs)}, файлов {len(files)}"
          + (f"; вне функций — {len(loose)}" if loose else ""))
    grouped = {}
    for f, line, func in calls:
        grouped.setdefault((f, func), []).append(line)
    short(sorted(grouped.items(), key=lambda g: (g[0][0], g[1][0])), show_all,
          lambda g: f"{g[0][0]}:{g[1][0]}  {g[0][1]}" + (f" (мест {len(g[1])})" if len(g[1]) > 1 else ""))
    tests = affected.Tests()
    direct = tests_for(tests, {name})
    via = tests_for(tests, {f.split("::")[-1] for f in funcs} - {"main"}) - direct
    print("Проверки:")
    names_line("прямо", {t for _, t in direct}, show_all)
    names_line("через вызывающих ещё", {t for _, t in via}, show_all)
    homes = sorted({d[0] for d in defs if d[0].startswith(SRC_PREFIX)})
    if homes:
        affected_line(homes, affected.Includes(), tests)
    for home in sorted({d[0] for d in defs})[:2]:
        log, total = history(home, commits, name)
        print(f"Git, {home}: коммитов файла {total}; где менялось число «{name}»:")
        short(log, True, lambda l: l)
    return 0


def show_file(path, show_all, commits):
    if os.path.isabs(path):
        path = os.path.relpath(os.path.realpath(path), PROJ)
    path = path[2:] if path.startswith("./") else path
    full = os.path.join(PROJ, path)
    if not os.path.isfile(full):
        print(f"{path}: файла нет")
        return 1
    print(path)
    if path.startswith(SRC_PREFIX):
        rel = path[len(SRC_PREFIX):]
        print(f"  часть: {'движок' if boundary.classify(rel) == 'engine' else 'игра'}")
    if path.endswith((".cpp", ".h")):
        p = Parsed(path)
        spaces = sorted({n for _, _, n in p.ns})
        print(f"  пространства имён: {', '.join(spaces) or '—'}; функций {len(p.funcs)},"
              f" типов {len([t for t in p.types if t[2]])}")
    inc = affected.Includes()
    if path.startswith(SRC_PREFIX) and path.endswith(".h"):
        rel = path[len(SRC_PREFIX):]
        direct = sorted(inc.users.get(rel, ()))
        every = inc.dependents_all(rel)
        print(f"  включают прямо {len(direct)}, всего зависят {len(every)}"
              f" (исходников {len([f for f in every if f.endswith('.cpp')])} из {len(inc.sources)})")
        short(direct, show_all, lambda f: f)
    tests = affected.Tests()
    affected_line([path], inc, tests)
    log, total = history(path, commits)
    print(f"Git: коммитов {total}, последние:")
    short(log, True, lambda l: l)
    return 0


# ----------------------------------------------------- самопроверка

SAMPLE = """
namespace n {
class A {
public:
    void f() { g(); }
private:
    struct Slot { int x = 0; void h() {} };
    enum class Phase { One, Two };
    A(int v) : x_(v), y_{v} {}
    void k() const;
    int x_, y_;
};
void A::k() const { f(); }
}
"""

def self_check():
    """Каждая проверка из RUN — определение в своём файле и вызов из main;
    файл проверок — функции разобраны; заголовок — его включают."""
    tests = affected.Tests()
    idx = Index()
    problems = []
    homes = {}
    for (prog, name), home in tests.home.items():
        homes.setdefault(home, set()).add(name)
    for home, names in homes.items():
        p = idx.parse(home)
        found = {f[3] for f in p.funcs}
        lost = sorted(names - found)
        if lost:
            problems.append(f"{home}: не разобраны тела проверок " + ", ".join(lost[:5]))
    # Весь путь поиска — на первой проверке каждой программы: определение
    # и вызов из main (RUN).
    for prog, f in affected.Tests.PROGRAMS:
        some = sorted(n for (pr, n) in tests.home if pr == prog)[:1]
        for name in some:
            defs, _, calls, _ = idx.find(name)
            if not any(d[2] == "функция" for d in defs):
                problems.append(f"{name}: не найдено определение")
            if not any(c[2] == "main" for c in calls):
                problems.append(f"{name}: не найден вызов из main ({f})")
    inc = affected.Includes()
    header = "core/types.h"
    if not inc.users.get(header):
        problems.append(f"{header}: не найдено, кто включает")
    # Разбор на образце: вложенные типы после спецификатора доступа,
    # список инициализации с «член{…}», метод вне класса.
    sample = Parsed("образец.h", SAMPLE)
    types = {t[2] for t in sample.types}
    funcs = {f[2] for f in sample.funcs}
    for want in ("n::A", "n::A::Slot", "n::A::Phase"):
        if want not in types:
            problems.append(f"образец: не найден тип {want}")
    for want in ("n::A::f", "n::A::Slot::h", "n::A::A", "n::A::k"):
        if want not in funcs:
            problems.append(f"образец: не найдена функция {want}")
    if problems:
        for p in problems:
            print(f"✗ Поиск по коду: {p}")
        return 1
    print(f"✓ Поиск по коду: тела проверок разобраны в файлах {len(homes)},"
          f" путь поиска проверен на {len(affected.Tests.PROGRAMS)} проверках, образец разобран")
    return 0


def main():
    # «lookup.py имя | head» — конец вывода, а не ошибка.
    signal.signal(signal.SIGPIPE, signal.SIG_DFL)
    args = sys.argv[1:]
    if args == ["--self-check"]:
        return self_check()
    show_all, commits, query = False, 5, None
    while args:
        a = args.pop(0)
        if a == "--all":
            show_all = True
        elif a == "--git" and args and args[0].isdigit():
            commits = int(args.pop(0))
        elif a.startswith("-"):
            print(f"lookup: неизвестный ключ {a} (есть --all, --git N, --self-check)")
            return 2
        else:
            query = a
    if not query:
        print("lookup: нужно имя или путь: lookup.py <имя>|<файл> [--all] [--git N]")
        return 2
    if "/" in query or os.path.isfile(os.path.join(PROJ, query)):
        return show_file(query, show_all, commits)
    return show_symbol(query, show_all, commits)


if __name__ == "__main__":
    sys.exit(main())
