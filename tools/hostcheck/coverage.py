#!/usr/bin/env python3
"""Отчёт покрытия проверок hostcheck (llvm-cov) — какие части кода
проверки ни разу не исполняют.

    coverage.py <программа проверок> <каталог .profraw> <каталог отчёта>

Зовёт его quick.sh --coverage (и run.sh --coverage) после прогона
проверок, собранных с -fprofile-instr-generate -fcoverage-mapping.

Порога нет (docs/audits/TESTING_AUDIT.md, §3, п. 3): отчёт — список
слепых зон, а не оценка. В TODO.md из него идёт только подтверждённое:
непокрытая ветвь, которая защищает срез или сохранения и которую
проверка может достать.

Пишет в каталог отчёта:
  summary.txt             — итог и подсистемы (каталоги src/): строки,
                            функции, ветви; файлы по числу непокрытых
                            строк
  uncovered-functions.txt — функции, которые не исполнила ни одна
                            проверка, по файлам, с номером строки
  uncovered-branches.txt  — ветви, у которых одна из сторон не
                            исполнялась ни разу, по файлам
  tests.profdata          — сведённые счётчики: по ним llvm-cov show
                            рисует исходник с подсветкой (команда — в
                            конце summary.txt)
На экран — итог и подсистемы.

Свои проверки (tools/) и чужой код (third_party) в отчёт не входят.
"""
import json
import os
import shutil
import subprocess
import sys

IGNORE = r'third_party|/tools/'


def tool(name):
    """llvm-profdata / llvm-cov той же версии, что clang по умолчанию,
    или с номером версии."""
    for cand in (name, name + '-18', name + '-19', name + '-17'):
        if shutil.which(cand):
            return cand
    sys.exit(f'✗ покрытие: нет {name} (apt-get install llvm)')


def pct(cov, total):
    return f'{100.0 * cov / total:5.1f} %' if total else '    — '


def src_rel(path):
    """Путь от app/src/main/cpp/src, если файл оттуда."""
    key = '/app/src/main/cpp/src/'
    i = path.find(key)
    return path[i + len(key):] if i >= 0 else path


def demangle(names):
    filt = shutil.which('llvm-cxxfilt') or shutil.which('llvm-cxxfilt-18') or shutil.which('c++filt')
    if not filt or not names:
        return {n: n for n in names}
    out = subprocess.run([filt], input='\n'.join(names), capture_output=True, text=True).stdout.split('\n')
    return {n: (out[i] if i < len(out) and out[i] else n) for i, n in enumerate(names)}


def main():
    if len(sys.argv) != 4:
        print(__doc__)
        return 2
    binary, profdir, outdir = sys.argv[1:]
    os.makedirs(outdir, exist_ok=True)
    raws = [os.path.join(profdir, f) for f in sorted(os.listdir(profdir)) if f.endswith('.profraw')]
    if not raws:
        print(f'✗ покрытие: в {profdir} нет счётчиков — проверки не запускались или собраны без покрытия')
        return 1
    profdata = os.path.join(outdir, 'tests.profdata')
    subprocess.run([tool('llvm-profdata'), 'merge', '-sparse', '-o', profdata] + raws, check=True)

    cov = tool('llvm-cov')
    common = ['-instr-profile', profdata, binary, '-ignore-filename-regex', IGNORE]
    # Полная выгрузка: функции со счётчиками и ветви по файлам.
    data = json.loads(subprocess.run([cov, 'export', '-skip-expansions'] + common,
                                     capture_output=True, text=True, check=True).stdout)['data'][0]

    files = []
    for f in data['files']:
        s = f['summary']
        files.append((src_rel(f['filename']), s, f.get('branches', [])))
    files.sort()
    if not files:
        print('✗ покрытие: в отчёте нет ни одного файла игры — объекты собраны без -fcoverage-mapping?')
        return 1

    # ---- подсистемы ----
    subs = {}
    for rel, s, _ in files:
        sub = rel.split('/')[0] if '/' in rel else '.'
        acc = subs.setdefault(sub, {'files': 0, 'lines': [0, 0], 'functions': [0, 0], 'branches': [0, 0]})
        acc['files'] += 1
        for k in ('lines', 'functions', 'branches'):
            acc[k][0] += s[k]['covered']
            acc[k][1] += s[k]['count']
    t = data['totals']
    head = f'{"подсистема":<14} {"файлов":>6}  {"строки":>8}  {"функции":>8}  {"ветви":>8}'
    rows = [head, '-' * len(head)]
    for sub in sorted(subs, key=lambda k: -(subs[k]['lines'][1] - subs[k]['lines'][0])):
        a = subs[sub]
        rows.append(f'{sub:<14} {a["files"]:>6}  {pct(*a["lines"]):>8}  {pct(*a["functions"]):>8}  '
                    f'{pct(*a["branches"]):>8}')
    rows.append('-' * len(head))
    rows.append(f'{"всего":<14} {len(files):>6}  {pct(t["lines"]["covered"], t["lines"]["count"]):>8}  '
                f'{pct(t["functions"]["covered"], t["functions"]["count"]):>8}  '
                f'{pct(t["branches"]["covered"], t["branches"]["count"]):>8}')
    total_line = (f'покрытие: строк {t["lines"]["covered"]} из {t["lines"]["count"]} '
                  f'({pct(t["lines"]["covered"], t["lines"]["count"]).strip()}), функций '
                  f'{t["functions"]["covered"]} из {t["functions"]["count"]}, ветвей '
                  f'{t["branches"]["covered"]} из {t["branches"]["count"]}')

    # ---- файлы по непокрытым строкам ----
    by_file = sorted(files, key=lambda x: -(x[1]['lines']['count'] - x[1]['lines']['covered']))
    frows = [f'{"непокрыто строк":>15}  {"строки":>8}  {"ветви":>8}  файл']
    for rel, s, _ in by_file:
        miss = s['lines']['count'] - s['lines']['covered']
        if miss == 0:
            continue
        frows.append(f'{miss:>15}  {pct(s["lines"]["covered"], s["lines"]["count"]):>8}  '
                     f'{pct(s["branches"]["covered"], s["branches"]["count"]):>8}  {rel}')

    # ---- функции, не исполненные ни разу ----
    # Встроенная функция заголовка попадает в выгрузку столько раз, сколько
    # объектов её включили; не исполнена — значит, ни в одном.
    seen = {}
    for fn in data['functions']:
        if not fn.get('filenames') or not fn.get('regions'):
            continue
        rel = src_rel(fn['filenames'][0])
        line = fn['regions'][0][0]
        key = (rel, line, fn['name'])
        seen[key] = seen.get(key, 0) + fn['count']
    dead = sorted(k for k, c in seen.items() if c == 0)
    names = demangle(sorted({k[2] for k in dead}))
    urows, cur = [], None
    for rel, line, name in dead:
        if rel != cur:
            urows.append(f'\n{rel}')
            cur = rel
        urows.append(f'  {line:>5}  {names.get(name, name)}')

    # ---- ветви с ни разу не исполненной стороной ----
    # Запись ветви: [строка, столбец, строка конца, столбец конца,
    # «да», «нет», файл, развёрнутый файл, вид]. Одна и та же ветвь из
    # заголовка повторяется по объектам — складываются счётчики.
    brows = []
    nbr = 0
    for rel, _, branches in files:
        acc = {}
        for b in branches:
            k = (b[0], b[1])
            yes, no = acc.get(k, (0, 0))
            acc[k] = (yes + b[4], no + b[5])
        miss = sorted((k, v) for k, v in acc.items() if v[0] == 0 or v[1] == 0)
        if not miss:
            continue
        brows.append(f'\n{rel}')
        for (line, col), (yes, no) in miss:
            side = 'ни разу' if yes == 0 and no == 0 else ('только «нет»' if yes == 0 else 'только «да»')
            brows.append(f'  {line:>5}:{col:<3} {side}')
            nbr += 1

    show = (f'llvm-cov show -format=html -output-dir {os.path.join(outdir, "html")} '
            f'-instr-profile {profdata} {binary} -ignore-filename-regex \'{IGNORE}\'')
    with open(os.path.join(outdir, 'summary.txt'), 'w', encoding='utf-8') as out:
        out.write(total_line + '\n\n' + '\n'.join(rows) + '\n\nФайлы по числу непокрытых строк:\n'
                  + '\n'.join(frows) + f'\n\nИсходник с подсветкой:\n  {show}\n')
    with open(os.path.join(outdir, 'uncovered-functions.txt'), 'w', encoding='utf-8') as out:
        out.write(f'Функции, которые не исполнила ни одна проверка: {len(dead)}\n'
                  + '\n'.join(urows) + '\n')
    with open(os.path.join(outdir, 'uncovered-branches.txt'), 'w', encoding='utf-8') as out:
        out.write(f'Ветви, у которых одна из сторон не исполнялась ни разу: {nbr}\n'
                  + '\n'.join(brows) + '\n')

    print('\n'.join(rows))
    print(f'✓ {total_line}; не исполнено функций: {len(dead)}, ветвей с неисполненной стороной: {nbr}')
    print(f'  отчёт: {outdir}/summary.txt, uncovered-functions.txt, uncovered-branches.txt')
    return 0


if __name__ == '__main__':
    sys.exit(main())
