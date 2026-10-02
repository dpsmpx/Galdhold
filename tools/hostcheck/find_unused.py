#!/usr/bin/env python3
"""
Ищет функции, объявленные в заголовках проекта и не вызванные ниоткуда.

Зачем. Три раза подряд находилось одно и то же: система написана
целиком, работает правильно и никем не вызывается. Ассортимент
торговца, который никому не выдавался. Уведомления о прогрессе
квестов, из-за чего семь квестов из десяти нельзя было выполнить.
Десяток звуковых событий, из-за чего бой шёл молча. Каждый раз это
находилось случайно — при чтении соседнего кода.

Такую дыру не видит ни компилятор (функция определена и слинкована),
ни тесты (их на неё не писали, раз её никто не звал), ни глаз
(в каждом отдельном файле всё выглядит правильно).

Два списка. «Мёртвые» — объявления, которых не зовёт никто: ни игра,
ни проверки, ни инструменты, ни полигон. Их удаляют или подключают, и
с --strict (так скрипт зовёт run.sh) непустой список роняет сборку.
«Не из игры» — то, что зовут одни tools/ и polygon/: заготовки для
тестов (questTrackerRect, graphicsRowRect), эталоны, с которыми тесты
сверяют быстрый путь (TerrainGenerator::oreAt), и то, что движок даёт
второму потребителю — полигону (DECISIONS, Р5). Этот список читают
глазами: система, которую игра не зовёт, прячется и здесь.

Полигон считается звонящим, а не «никем», потому что он — второй
потребитель движка, а не инструмент сборки: движок обязан годиться и
ему. Пока его здесь не было, движковый снимок кадра
(vk::Context::requestFrameShot), которым полигон меряет картинку на
устройстве, читался как мёртвый код.

Взятие адреса (&Класс::метод) считается вызовом, строка, начатая
словом оператора (return, else, case), — не объявлением.

    ./tools/hostcheck/find_unused.py            — оба списка
    ./tools/hostcheck/find_unused.py --strict   — и код 1, если есть мёртвые
"""
import re
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
SRC = ROOT / "app/src/main/cpp/src"
TOOLS = ROOT / "tools"
POLYGON = ROOT / "polygon/src"

# Объявление функции в заголовке: возвращаемый тип, имя, скобки, ';'
#
# Отступ — не глубже двух уровней (пространство имён, класс, вложенный
# класс): глубже лежат тела встроенных функций, и строка
# «glm::vec3 n(planes[i]);» там — переменная, а не объявление.
DECL = re.compile(
    r"^[ \t]{0,8}(?!#)(?:[A-Za-z_][\w:<>,\s\*&]*?\s[\*&]?\s*)"
    r"([a-z][A-Za-z0-9_]*)\s*\([^;{]*\)\s*(?:const\s*)?;\s*$",
    re.M,
)
NOT_FUNCTIONS = {"if", "for", "while", "switch", "return", "sizeof", "operator", "else",
                 "constexpr"}


def strip_comments(text):
    return re.sub(r"//[^\n]*", "", text)


def count_calls(name, texts):
    pattern = re.compile(r"(?<![\w])(?:\w+::)?" + re.escape(name) + r"\s*\(")
    # Взятие адреса — тоже вызов: &ChunkManager::jobMesh уходит в
    # планировщик и зовётся оттуда.
    address = re.compile(r"&\s*(?:\w+::)+" + re.escape(name) + r"\b")
    # Объявление в заголовке и определение в .cpp вызовами не
    # считаются. Строка, начатая словом оператора, — не объявление:
    # «else syncPuppet(a);», «default: buildEnglish();» и
    # «return f(x);» по виду похожи на «тип имя(...);», и все такие
    # вызовы прежде в счёт не шли — функция, которую зовут только
    # так, попадала в список мёртвых.
    stmt = r"(?!(?:return|else|case|default|throw|goto|co_return|delete|new|do)\b)"
    as_decl = re.compile(r"^" + stmt + r"[A-Za-z_][\w:<>,\s\*&]*\s[\*&]?" + re.escape(name) + r"\s*\(")
    as_def = re.compile(r"^" + stmt + r"[A-Za-z_][\w:<>,\s\*&]*\s[\*&]?(?:\w+::)+" + re.escape(name) + r"\s*\(")

    calls = 0
    for text in texts.values():
        # Сперва — есть ли имя в файле вообще: регулярных выражений на
        # каждую строку каждого файла выходило под сто миллионов.
        if name not in text:
            continue
        for line in text.split("\n"):
            if name not in line:
                continue
            if address.search(line):
                calls += 1
                continue
            if not pattern.search(line):
                continue
            stripped = line.strip()
            if stripped.endswith(";") and as_decl.match(stripped):
                continue
            if as_def.match(stripped):
                continue
            calls += 1
    return calls


def main():
    strict = "--strict" in sys.argv[1:]
    files = sorted(SRC.rglob("*.h")) + sorted(SRC.rglob("*.cpp"))
    texts = {p: strip_comments(p.read_text(encoding="utf-8", errors="ignore")) for p in files}
    tool_files = [p for p in sorted(TOOLS.rglob("*.cpp")) + sorted(TOOLS.rglob("*.h"))
                  if "include" not in p.parts]
    tool_files += sorted(POLYGON.rglob("*.cpp")) + sorted(POLYGON.rglob("*.h"))
    tool_texts = {p: strip_comments(p.read_text(encoding="utf-8", errors="ignore"))
                  for p in tool_files}

    declared = {}
    for p in files:
        if p.suffix != ".h":
            continue
        for m in DECL.finditer(texts[p]):
            name = m.group(1)
            if name not in NOT_FUNCTIONS:
                declared.setdefault(name, p)

    dead, tools_only = [], []
    for name, hdr in declared.items():
        if count_calls(name, texts) > 0:
            continue
        where = str(hdr.relative_to(ROOT))
        if count_calls(name, tool_texts) > 0:
            tools_only.append((name, where))
        else:
            dead.append((name, where))

    dead.sort()
    tools_only.sort()
    print(f"объявлений в заголовках: {len(declared)}")
    print(f"мёртвых (не зовёт никто): {len(dead)}")
    for name, hdr in dead:
        print(f"  {name:<32} {hdr}")
    print(f"\nне из игры — проверки, инструменты, полигон: {len(tools_only)}")
    for name, hdr in tools_only:
        print(f"  {name:<32} {hdr}")
    print(
        "\nМёртвое — удалить или подключить. Второй список читать глазами:\n"
        "заготовка для теста законна, система, которую игра не зовёт, — нет."
    )
    return 1 if strict and dead else 0


if __name__ == "__main__":
    # Вывод длинный, его естественно смотреть через head или less.
    # Без этого закрытая труба роняет скрипт трассировкой.
    import signal
    try:
        signal.signal(signal.SIGPIPE, signal.SIG_DFL)
    except (AttributeError, ValueError):
        pass
    sys.exit(main())
