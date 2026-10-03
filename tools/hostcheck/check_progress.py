#!/usr/bin/env python3
"""Готовность проекта в README: оценка и счёт пунктов ROADMAP.

В README, раздел «Готовность», — две полосы на каждую цель: первый
релиз в Steam и все задачи. «Оценка» — взвешенная, с учётом размера
работ; её считает человек или сессия и записывает строкой «Итог для
README» в docs/audits/RESOURCES_AND_PROGRESS.md. «Счёт» — доля
закрытых пунктов; его считает этот скрипт:

- пункт — флажок `[+]` (сделано) или `[ ]` (открыто) в начале
  заголовка, строки списка или строки таблицы, вне блоков кода;
- задача — заголовок ROADMAP/ROADMAP.md с флажком; если у неё есть
  шаги с флажками (в её блоке или в её файле — ссылка в заголовке),
  считаются шаги, иначе — сама задача одним пунктом;
- к первому релизу в Steam относится всё, кроме задач с пометкой
  «Версия 1: после выпуска…» и этапов «После выпуска версии 1»;
  задача «входит частично» считается целиком — счёт строже оценки.

Пункты разного размера: королевства и починка кнопки весят по одному.
Поэтому рядом с счётом — оценка, а не вместо неё.

Без ключей — проверка: блок в README совпадает с тем, что дали бы
ROADMAP и оценка сейчас (так его держит hostcheck). С ключом --write —
переписать блок. --show — напечатать счёт по задачам.
"""
import os
import re
import sys

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ROADMAP_DIR = os.path.join(PROJ, 'ROADMAP')
ROADMAP = os.path.join(ROADMAP_DIR, 'ROADMAP.md')
README = os.path.join(PROJ, 'README.md')
ESTIMATE = os.path.join(PROJ, 'docs', 'audits', 'RESOURCES_AND_PROGRESS.md')

BEGIN = '<!-- готовность: начало — пишет tools/hostcheck/check_progress.py --write -->'
END = '<!-- готовность: конец -->'

TASK = re.compile(r'^(#{1,4}) ((?:<a id="[^"]+"></a>)*)\[([ +])\] (.*)$')
STEP = re.compile(r'^\s*(?:>\s*)*(?:#{1,6}\s+|[-*]\s+|\d+\.\s+|\|\s*)\[([ +])\]')
LINK = re.compile(r'\]\(\./([^)#]+\.md)\)')
ESTIMATE_LINE = re.compile(
    r'Итог для README:\*\* первый релиз в Steam — (\d+) %, все задачи — (\d+) % \(([^)]+)\)')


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
            done += m.group(1) == '+'
    return done, total


def label_of(block):
    m = re.search(r'\*\*Версия 1:\*\*\s*([^\n]*)', block)
    return m.group(1).strip() if m else None


def after_release(label):
    """«После выпуска» — первое, что сказано о версии 1."""
    text = re.sub(r'^решени[ея] автора[^—]*—\s*', '', label)
    text = re.sub(r'^предложение\s*—\s*', '', text)
    return text.startswith('после')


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
        name = re.sub(r'\[([^\]]*)\]\([^)]*\)', r'\1', m.group(4))
        closed = m.group(3) == '+'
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
    print('  ok   готовность в README сходится с ROADMAP и оценкой')


if __name__ == '__main__':
    main()
