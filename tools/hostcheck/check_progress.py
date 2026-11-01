#!/usr/bin/env python3
"""Готовность проекта в README и порядок ROADMAP: номера, оглавление, ссылки.

В README, раздел «Готовность», — две полосы на каждую цель: первый
релиз в Steam и все задачи. «Оценка» — взвешенная, с учётом размера
работ; её считает человек или сессия и записывает строкой «Итог для
README» в docs/audits/RESOURCES_AND_PROGRESS.md. «Счёт» — доля
закрытых пунктов; его считает этот скрипт:

- пункт — флажок в начале заголовка, строки списка или строки таблицы,
  вне блоков кода: сделано — `[x]` (флажок GitHub), `[+]` (прежний
  вид) или ✅; открыто — `[ ]` или ⬜;
- задача — заголовок ROADMAP/ROADMAP.md с флажком; если у неё есть
  шаги с флажками (в её блоке или в её файле — ссылка в заголовке),
  считаются шаги, иначе — сама задача одним пунктом;
- к первому релизу в Steam относится всё, кроме задач с пометкой
  «Версия 1: после выпуска…» и этапов «После выпуска версии 1»;
  задача «входит частично» считается целиком — счёт строже оценки.

Пункты разного размера: королевства и починка кнопки весят по одному.
Поэтому рядом с счётом — оценка, а не вместо неё.

ROADMAP — как техзадание: разделы пронумерованы (1, 1.1, 3.2.4), у
каждого раздела — якорь `<a id="…">`, оглавление — флажками и
ссылками. Номера и оглавление пишет этот скрипт по заголовкам:
вставил задачу — `--write` перенумерует и допишет оглавление; заметка
пункта оглавления после тире — ручная, она сохраняется. Ссылки на
разделы — по якорю, он от номера не зависит. Проверяются и ссылки
всех файлов ROADMAP/: файл есть, якорь (свой или заголовка GitHub)
есть.

Без ключей — проверка: блок в README, номера и оглавление ROADMAP
совпадают с тем, что дали бы заголовки и оценка сейчас, а ссылки
рабочие (так их держит hostcheck). С ключом --write — переписать
номера, оглавление и блок README. --show — напечатать счёт по задачам.
"""
import glob
import os
import re
import sys
import urllib.parse

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ROADMAP_DIR = os.path.join(PROJ, 'ROADMAP')
ROADMAP = os.path.join(ROADMAP_DIR, 'ROADMAP.md')
README = os.path.join(PROJ, 'README.md')
ESTIMATE = os.path.join(PROJ, 'docs', 'audits', 'RESOURCES_AND_PROGRESS.md')

BEGIN = '<!-- готовность: начало — пишет tools/hostcheck/check_progress.py --write -->'
END = '<!-- готовность: конец -->'
TOC_BEGIN = '<!-- оглавление: начало — пишет tools/hostcheck/check_progress.py --write -->'
TOC_END = '<!-- оглавление: конец -->'

DONE = '[x]|[X]|[+]|✅'
FLAG = r'(\[[ +xX]\]|✅|⬜)'
TASK = re.compile(r'^(#{1,4}) ((?:<a id="[^"]+"></a>)*)' + FLAG + r' (.*)$')
STEP = re.compile(r'^\s*(?:>\s*)*(?:#{1,6}\s+|[-*]\s+|\d+\.\s+|\|\s*)' + FLAG)
LINK = re.compile(r'\]\(\./([^)#]+\.md)\)')
ESTIMATE_LINE = re.compile(
    r'Итог для README:\*\* первый релиз в Steam — (\d+) %, все задачи — (\d+) % \(([^)]+)\)')
# Раздел ROADMAP: уровень, якоря, флажок, номер, название.
SECTION = re.compile(r'^(#{2,4}) ((?:<a id="[^"]+"></a>)*)(?:' + FLAG +
                     r' )?(?:(\d+(?:\.\d+)*)\. )?(.*)$')
# Разделы без номера: легенда и само оглавление.
UNNUMBERED = ('how-to-read', 'contents')


def is_done(flag):
    return flag in DONE.split('|')


def lines_outside_code(text):
    fenced = False
    for line in text.split('\n'):
        if line.lstrip().startswith('```'):
            fenced = not fenced
            continue
        if not fenced:
            yield line


def steps_in(lines):
    done = total = 0
    for line in lines:
        m = STEP.match(line)
        if m:
            total += 1
            done += is_done(m.group(1))
    return done, total


def label_of(block):
    m = re.search(r'\*\*Версия 1:\*\*\s*([^\n]*)', block)
    return m.group(1).strip() if m else None


def after_release(label):
    """«После выпуска» — первое, что сказано о версии 1."""
    text = re.sub(r'^решени[ея] автора[^—]*—\s*', '', label)
    text = re.sub(r'^предложение\s*—\s*', '', text)
    # «не входит — после…» — тоже после выпуска, а не «входит».
    text = re.sub(r'^не входит\s*—\s*', '', text)
    return text.startswith('после')


def plain(title):
    """Название без разметки ссылок."""
    return re.sub(r'\[([^\]]*)\]\([^)]*\)', r'\1', title)


def tasks():
    """Задачи ROADMAP: (якорь, название, сделана, к релизу, сделано, всего)."""
    text = open(ROADMAP, encoding='utf-8').read()
    lines = list(lines_outside_code(text))
    heads = [i for i, l in enumerate(lines) if l.startswith('#')]
    out = []
    for n, i in enumerate(heads):
        m = TASK.match(lines[i])
        if not m:
            continue
        end = heads[n + 1] if n + 1 < len(heads) else len(lines)
        body = lines[i + 1:end]
        block = '\n'.join(body)
        anchors = re.findall(r'id="([^"]+)"', m.group(2))
        name = plain(m.group(4))
        closed = is_done(m.group(3))
        done, total = steps_in(body)
        link = LINK.search(m.group(4))
        if link:
            path = os.path.join(ROADMAP_DIR, link.group(1).replace('%20', ' '))
            if not os.path.exists(path):
                sys.exit(f'check_progress: нет файла задачи {path}')
            d, t = steps_in(lines_outside_code(open(path, encoding='utf-8').read()))
            done, total = done + d, total + t
        if total == 0:
            done, total = int(closed), 1
        label = label_of(block)
        if label is not None:
            release = not after_release(label)
        elif closed:
            release = True
        elif anchors and anchors[0].startswith('stage-'):
            release = not re.search(r'^> После выпуска', block, re.M)
        else:
            sys.exit(f'check_progress: у открытой задачи «{name}» нет пометки '
                     '«**Версия 1:**» (ROADMAP.md, «Как читать»)')
        out.append((anchors[0] if anchors else '', name, closed, release, done, total))
    return out


# ---- Номера и оглавление ----

def structure(text):
    """ROADMAP с номерами и оглавлением по заголовкам: новый текст.

    Номер — место раздела: заголовок второго уровня — 1, 2, …,
    третьего — 1.1, четвёртого — 1.1.1. Флажок задачи в заголовке —
    глифом (✅ сделано, ⬜ открыто): заголовок флажком GitHub не
    рисуется. Оглавление — список ссылок по якорям; у задачи — флажок
    GitHub, заметка после тире — прежняя.
    """
    lines = text.split('\n')
    if TOC_BEGIN not in lines or TOC_END not in lines:
        sys.exit('check_progress: в ROADMAP.md нет оглавления с метками начала и конца')
    a, b = lines.index(TOC_BEGIN), lines.index(TOC_END)
    notes = {}
    for l in lines[a + 1:b]:
        m = re.search(r'\]\(#([^)]+)\)(.*)$', l)
        if m:
            notes[m.group(1)] = m.group(2)

    counters = [0, 0, 0]
    entries = []
    fenced = False
    for k, l in enumerate(lines):
        if l.lstrip().startswith('```'):
            fenced = not fenced
            continue
        if fenced or a <= k <= b:
            continue
        m = SECTION.match(l)
        if not m:
            continue
        hashes, anchor_html, flag, _, title = m.groups()
        level = len(hashes)
        ids = re.findall(r'id="([^"]+)"', anchor_html)
        if not ids:
            sys.exit(f'check_progress: у раздела ROADMAP.md без якоря нет ссылки из '
                     f'оглавления — дать <a id="…">: {l}')
        if ids[0] in UNNUMBERED:
            continue
        depth = level - 2
        counters[depth] += 1
        for d in range(depth + 1, 3):
            counters[d] = 0
        if any(counters[d] == 0 for d in range(depth)):
            sys.exit(f'check_progress: раздел ROADMAP.md уровнем глубже родителя: {l}')
        number = '.'.join(str(c) for c in counters[:depth + 1])
        glyph = ''
        if flag is not None:
            glyph = ('✅' if is_done(flag) else '⬜') + ' '
        lines[k] = f'{hashes} {anchor_html}{glyph}{number}. {title}'
        box = '' if flag is None else ('[x] ' if is_done(flag) else '[ ] ')
        note = notes.get(ids[0], '')
        if box == '[x] ' and note.strip() == '— сделано':
            note = ''   # флажок уже говорит это
        entries.append(f'{"  " * depth}- {box}[{number}. {plain(title)}](#{ids[0]}){note}')
    return '\n'.join(lines[:a + 1] + entries + lines[b:])


def slug(title):
    """Якорь заголовка, как его делает GitHub."""
    t = re.sub(r'<[^>]+>', '', title)
    t = plain(t).strip().lower()
    t = re.sub(r'[^\w\- ]', '', t)
    return t.replace(' ', '-')


def anchors_of(path, cache={}):
    if path not in cache:
        text = open(path, encoding='utf-8').read()
        ids = set(re.findall(r'<a id="([^"]+)"', text))
        seen = {}
        for line in lines_outside_code(text):
            m = re.match(r'^#{1,6}\s+(.*)$', line)
            if m:
                s = slug(m.group(1))
                n = seen.get(s, 0)
                ids.add(s if n == 0 else f'{s}-{n}')
                seen[s] = n + 1
        cache[path] = ids
    return cache[path]


def broken_links():
    """Ссылки файлов ROADMAP/ на несуществующие файлы и якоря."""
    out = []
    for path in sorted(glob.glob(os.path.join(ROADMAP_DIR, '*.md'))):
        text = open(path, encoding='utf-8').read()
        for n, line in enumerate(lines_outside_code(text), 1):
            for target in re.findall(r'\]\(([^)\s]+)\)', line):
                if re.match(r'^[a-z]+:', target):
                    continue
                file, _, frag = target.partition('#')
                where = path
                if file:
                    where = os.path.normpath(os.path.join(os.path.dirname(path),
                                                          urllib.parse.unquote(file)))
                    if not os.path.exists(where):
                        out.append(f'{os.path.relpath(path, PROJ)}: нет файла {target}')
                        continue
                if frag and where.endswith('.md') and \
                        urllib.parse.unquote(frag) not in anchors_of(where):
                    out.append(f'{os.path.relpath(path, PROJ)}: нет якоря {target}')
    return out


def estimate():
    text = open(ESTIMATE, encoding='utf-8').read()
    m = ESTIMATE_LINE.search(text)
    if not m:
        sys.exit('check_progress: в docs/audits/RESOURCES_AND_PROGRESS.md нет строки '
                 '«**Итог для README:** первый релиз в Steam — N %, все задачи — N % (дата)»')
    return int(m.group(1)), int(m.group(2)), m.group(3)


def bar(pct):
    full = round(pct / 5)
    return '`' + '█' * full + '░' * (20 - full) + '`'


def block():
    ts = tasks()
    rd = sum(t[4] for t in ts if t[3])
    rt = sum(t[5] for t in ts if t[3])
    ad = sum(t[4] for t in ts)
    at = sum(t[5] for t in ts)
    steam, full, date = estimate()
    rp, ap = round(100 * rd / rt), round(100 * ad / at)
    return '\n'.join([
        BEGIN,
        '| Готовность | Оценка на ' + date + ' | Счёт пунктов ROADMAP |',
        '|---|---|---|',
        f'| **Первый релиз в Steam** | {bar(steam)} {steam} % | {bar(rp)} {rp} % — {rd} из {rt} |',
        f'| **Все задачи** | {bar(full)} {full} % | {bar(ap)} {ap} % — {ad} из {at} |',
        END,
    ])


def main():
    if '--show' in sys.argv:
        for anchor, name, closed, release, done, total in tasks():
            print(f'{"В1" if release else "  "} {done:3}/{total:<3} {anchor:24} {name[:60]}')
        print(block())
        return
    roadmap = open(ROADMAP, encoding='utf-8').read()
    ordered = structure(roadmap)
    if '--write' in sys.argv:
        if ordered != roadmap:
            open(ROADMAP, 'w', encoding='utf-8').write(ordered)
            print('check_progress: номера и оглавление ROADMAP.md обновлены')
    elif ordered != roadmap:
        print('check_progress: номера или оглавление ROADMAP.md устарели — разделы или '
              'флажки изменились. Обновить: python3 tools/hostcheck/check_progress.py --write')
        sys.exit(1)

    bad = broken_links()
    if bad:
        for b in bad:
            print(f'check_progress: {b}')
        sys.exit(1)

    want = block()
    text = open(README, encoding='utf-8').read()
    a, b = text.find(BEGIN), text.find(END)
    if a < 0 or b < a:
        sys.exit('check_progress: в README.md нет блока готовности (метки начала и конца)')
    have = text[a:b + len(END)]
    if '--write' in sys.argv:
        if have != want:
            open(README, 'w', encoding='utf-8').write(text[:a] + want + text[b + len(END):])
            print('check_progress: блок готовности в README.md обновлён')
        return
    if have != want:
        print('check_progress: блок готовности в README.md устарел — ROADMAP или оценка '
              'изменились. Обновить: python3 tools/hostcheck/check_progress.py --write')
        sys.exit(1)
    print('  ok   готовность в README сходится с ROADMAP и оценкой; номера, оглавление '
          'и ссылки ROADMAP в порядке')


if __name__ == '__main__':
    main()
