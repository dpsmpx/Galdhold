#!/usr/bin/env python3
"""Все строки игры — одной таблицей для вычитки.

ROADMAP «Юридическая и языковая вычитка», шаг 2: ключ, английский,
русский, где показывается, длина. Строки игры лежат в двух местах:

  * таблица ключей интерфейса — config/localization.cpp, массивы EN и
    RU по config::StrKey (ключ — имя StrKey);
  * текст рядом с содержимым — английский в data/content/*.toml и в
    коде (cfg::tr, cfg::trf), перевод — data/content/lang/ru.toml
    (ключ — сам английский текст).

«Где» — для ключа интерфейса раздел таблицы (комментарий «---- … ----»
над ним), для текста содержимого — файлы, в которых он объявлен, и
раздел ru.toml. Длина — в символах, а не байтах: по ней видно, что
русская строка длиннее английской настолько, что может не влезть
(вёрстку решают снимки tools/uishot).

    tools/strings/export.py [--out build/strings/strings.csv]

Таблица — CSV в UTF-8 с BOM (открывается в табличном редакторе как
есть); на экран — итог: сколько строк, сколько без перевода, сколько
переведено «как есть», самые длинные. Код возврата 0 всегда: проверку
пропусков ведёт hostcheck, здесь — только выгрузка.
"""
import argparse
import csv
import os
import re
import sys
import tomllib

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(PROJ, 'app', 'src', 'main', 'cpp', 'src')
CONTENT = os.path.join(PROJ, 'app', 'src', 'main', 'data', 'content')
LOC = os.path.join(SRC, 'config', 'localization.cpp')
RU_TOML = os.path.join(CONTENT, 'lang', 'ru.toml')

STR = r'"(?:[^"\\]|\\.)*"'
ENTRY = re.compile(r'/\*\s*(\w+)\s*\*/\s*((?:' + STR + r'\s*)+),')
SECTION = re.compile(r'//\s*-{2,}\s*(.+?)\s*-{2,}')
TR_CALL = re.compile(r'\btrf?\(\s*((?:' + STR + r'\s*)+)[,)]')


def unquote(literals):
    """Склеенные литералы C++ — одной строкой, с разобранными \\n и \\"."""
    out = []
    for lit in re.findall(STR, literals):
        body = lit[1:-1]
        out.append(re.sub(r'\\(.)', lambda m: {'n': '\n', 't': '\t'}.get(m.group(1), m.group(1)), body))
    return ''.join(out)


def table(text, name):
    """Массив name из localization.cpp: [(ключ, строка, раздел)]."""
    start = text.index('static const char* %s[STR_KEY_COUNT] = {' % name)
    end = text.index('\n};', start)
    body = text[start:end]
    rows, section, pos = [], '', 0
    for m in ENTRY.finditer(body):
        for s in SECTION.finditer(body, pos, m.start()):
            section = s.group(1)
        pos = m.end()
        rows.append((m.group(1), unquote(m.group(2)), section))
    return rows


def ru_sections():
    """Раздел ru.toml для каждого ключа — по комментарию «# ---- … ----»."""
    sections, section = {}, ''
    with open(RU_TOML, encoding='utf-8') as f:
        for line in f:
            s = re.match(r'#\s*-{2,}\s*(.+?)\s*-{2,}', line)
            if s:
                section = s.group(1)
                continue
            k = re.match(r'\s*"((?:[^"\\]|\\.)*)"\s*=', line)
            if k:
                sections[tomllib.loads('k = "%s"' % k.group(1))['k']] = section
    return sections


def sources():
    """Файлы, в которых объявлен английский текст содержимого."""
    found = {}

    def add(text, where):
        found.setdefault(text, set()).add(where)

    def walk(node, where):
        if isinstance(node, dict):
            for v in node.values():
                walk(v, where)
        elif isinstance(node, list):
            for v in node:
                walk(v, where)
        elif isinstance(node, str):
            add(node, where)

    for name in sorted(os.listdir(CONTENT)):
        if name.endswith('.toml'):
            with open(os.path.join(CONTENT, name), 'rb') as f:
                walk(tomllib.load(f), 'content/' + name)
    for root, _, files in os.walk(SRC):
        for name in sorted(files):
            if not name.endswith(('.cpp', '.h')):
                continue
            path = os.path.join(root, name)
            with open(path, encoding='utf-8') as f:
                text = f.read()
            for m in TR_CALL.finditer(text):
                add(unquote(m.group(1)), os.path.relpath(path, SRC))
    return found


def main():
    ap = argparse.ArgumentParser(description='Все строки игры — одной таблицей для вычитки.')
    ap.add_argument('--out', default=os.path.join(PROJ, 'build', 'strings', 'strings.csv'))
    args = ap.parse_args()

    with open(LOC, encoding='utf-8') as f:
        loc = f.read()
    en, ru = table(loc, 'EN'), table(loc, 'RU')
    if [k for k, _, _ in en] != [k for k, _, _ in ru]:
        print('✗ таблицы EN и RU в localization.cpp разошлись по ключам', file=sys.stderr)
        return 1
    with open(RU_TOML, 'rb') as f:
        ru_toml = tomllib.load(f)
    sections, found = ru_sections(), sources()

    rows = []
    for (key, e, section), (_, r, _) in zip(en, ru):
        if key == 'None':
            continue
        rows.append(('StrKey::' + key, e, r, 'интерфейс: ' + section if section else 'интерфейс'))
    for e, r in ru_toml.items():
        where = sorted(found.get(e, ()))
        if sections.get(e):
            where.append('ru.toml: ' + sections[e])
        rows.append((e, e, r, '; '.join(where)))

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, 'w', encoding='utf-8-sig', newline='') as f:
        w = csv.writer(f)
        w.writerow(['ключ', 'EN', 'RU', 'где', 'символов EN', 'символов RU'])
        for key, e, r, where in rows:
            w.writerow([key, e, r, where, len(e), len(r)])

    # Текст содержимого без строки в ru.toml — его hostcheck ловит по
    # реестрам; здесь — то, что видно из файлов и кода.
    untranslated = sorted(t for t in found if t not in ru_toml and re.search('[A-Za-z]{2}', t)
                          and any(w.startswith('content/') for w in found[t]))
    same = [(k, e) for k, e, r, _ in rows if e == r and re.search('[A-Za-z]{2}', e)]
    longest = sorted(rows, key=lambda x: len(x[2]), reverse=True)[:5]
    print('✓ строк: %d (интерфейс %d, содержимое %d) — %s'
          % (len(rows), len(en) - 1, len(ru_toml), os.path.relpath(args.out, PROJ)))
    print('  русский совпадает с английским: %d' % len(same))
    for k, e in same[:10]:
        print('    %s — %s' % (k, e.replace('\n', ' ')[:60]))
    print('  текст из файлов содержимого без строки в ru.toml (не всё из него показывается): %d'
          % len(untranslated))
    print('  самые длинные по-русски:')
    for k, _, r, _ in longest:
        print('    %d — %s' % (len(r), k[:60].replace('\n', ' ')))
    return 0


if __name__ == '__main__':
    sys.exit(main())
