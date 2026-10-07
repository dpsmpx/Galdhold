#!/usr/bin/env python3
"""Генерация мира не зависит от платформы (DECISIONS Р2, «Один мир на
всех платформах»).

Мир по одному зерну одинаков бит в бит на телефоне (ARM64), Windows и
Linux. Ломают это две вещи, и обе компилятору безразличны:

  * функции libm — sin, cos, exp, log, pow, atan2 и подобные у glibc,
    bionic и MinGW свои и расходятся в последнем бите. Генератор зовёт
    вместо них dmath:: (core/det_math.h) — только сложение, вычитание,
    умножение и деление;
  * вольности компилятора — перестановки -ffast-math и слияние a*b+c в
    FMA на ARM64. Каждый файл генератора начинается строгой плавающей
    точкой: #include "../core/det_math.h" и STRICT_FP_BEGIN — до
    остальных включений, чтобы строгими были и встроенные функции
    заголовков.

Файлы генератора — список tools/worldhash/run.sh (его сравнивает между
платформами tools/worldhash) и core/det_math.cpp. Проверка смотрит их и
все наши заголовки, которые они включают, — там тоже нельзя звать libm.
Сам сторож результата — tools/worldhash: Linux, Windows под Wine и ARM64
под qemu.
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from check_android_api import strip_noise          # noqa: E402

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(PROJ, 'app', 'src', 'main', 'cpp', 'src')
WORLDHASH = os.path.join(PROJ, 'tools', 'worldhash', 'run.sh')

# Функции, результат которых у каждой libm свой. sqrt, floor, fabs,
# fmod, lround и подобные IEEE задаёт однозначно — они разрешены.
LIBM = ('sin', 'cos', 'tan', 'exp', 'exp2', 'expm1', 'log', 'log2', 'log10', 'log1p',
        'pow', 'atan', 'atan2', 'asin', 'acos', 'sinh', 'cosh', 'tanh', 'asinh', 'acosh',
        'atanh', 'cbrt', 'hypot', 'erf', 'erfc', 'tgamma', 'lgamma', 'sincos')
CALL = re.compile(r'(?:\bstd::|\bglm::|(?<![\w:.>]))(' + '|'.join(LIBM) + r')f?\s*\(')
INCLUDE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.M)


def generator_files():
    """Файлы генератора из tools/worldhash/run.sh: `for f in …; do
    SOURCES+=("$SRC/<каталог>/$f.cpp")`."""
    text = open(WORLDHASH, encoding='utf-8').read()
    out = []
    for names, folder in re.findall(
            r'for f in ([^;]+); do SOURCES\+=\("\$SRC/([a-z_]+)/\$f\.cpp"\)', text.replace('\\\n', ' ')):
        if folder != 'world':
            continue
        out += [f'world/{n}.cpp' for n in names.split()]
    return out


def includes_of(rel):
    """Наши заголовки, которые файл включает (без системных и чужих)."""
    path = os.path.join(SRC, rel)
    text = open(path, encoding='utf-8').read()
    out = []
    for inc in INCLUDE.findall(text):
        cand = os.path.normpath(os.path.join(os.path.dirname(rel), inc))
        if os.path.isfile(os.path.join(SRC, cand)):
            out.append(cand.replace(os.sep, '/'))
    return out


def prologue_ok(rel):
    """Первая строка кода — включение core/det_math.h, вторая —
    STRICT_FP_BEGIN, и до них нет других включений."""
    want = '#include "det_math.h"' if rel == 'core/det_math.cpp' else '#include "../core/det_math.h"'
    code = []
    in_block = False
    for line in open(os.path.join(SRC, rel), encoding='utf-8'):
        t = line.strip()
        if in_block:
            in_block = '*/' not in t
            continue
        if t.startswith('/*'):
            in_block = '*/' not in t
            continue
        if not t or t.startswith('//'):
            continue
        code.append(t)
        if len(code) == 2:
            break
    return code == [want, 'STRICT_FP_BEGIN']


def main():
    errors = []
    gen = generator_files()
    if len(gen) < 5:
        print('✗ один мир: не разобран список файлов генератора в tools/worldhash/run.sh')
        return 1
    files = gen + ['core/det_math.cpp']

    for rel in files:
        if not os.path.isfile(os.path.join(SRC, rel)):
            errors.append(f'{rel}: файла нет, а tools/worldhash/run.sh его собирает')
            continue
        if not prologue_ok(rel):
            errors.append(f'{rel}: первыми строками кода должны идти '
                          f'#include "../core/det_math.h" и STRICT_FP_BEGIN — до остальных включений')

    # Файлы генератора и наши заголовки, которые они включают (транзитивно).
    seen, todo = set(), [f for f in files if os.path.isfile(os.path.join(SRC, f))]
    while todo:
        rel = todo.pop()
        if rel in seen:
            continue
        seen.add(rel)
        todo += [i for i in includes_of(rel) if i not in seen]
    for rel in sorted(seen):
        if rel.startswith('core/det_math.'):
            continue
        text = strip_noise(open(os.path.join(SRC, rel), encoding='utf-8').read())
        for m in CALL.finditer(text):
            line = text.count('\n', 0, m.start()) + 1
            errors.append(f'{rel}:{line}: {m.group(0).strip()} — функция libm в генераторе мира: '
                          f'у каждой платформы она своя; нужна dmath::{m.group(1)} (core/det_math.h)')

    wh = open(WORLDHASH, encoding='utf-8').read()
    if '-ffp-contract=off' not in wh:
        errors.append('tools/worldhash/run.sh: флаги без -ffp-contract=off — сравнение мерит не ту сборку')

    if errors:
        print('✗ Один мир на всех платформах (DECISIONS Р2):')
        for e in errors:
            print('    ' + e)
        return 1
    print(f'✓ один мир: генератор ({len(files)} файлов, {len(seen)} с заголовками) — строгая '
          f'плавающая точка и без libm')
    return 0


if __name__ == '__main__':
    sys.exit(main())
