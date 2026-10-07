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

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(PROJ, 'app', 'src', 'main', 'cpp', 'src')
WORLDHASH = os.path.join(PROJ, 'tools', 'worldhash', 'run.sh')

# Сверх списка worldhash: вход генерации в игре и места угодий и жителей
# деревни, которые тоже выводятся из зерна (docs/WORLD_GENERATION.md §9б).
# Они проверяются сами, без своих заголовков: те тянут анимацию и время
# суток, к миру не относящиеся.
EXTRA = ['world/chunk_manager.cpp', 'settlement/settlement.cpp']

# Функции, результат которых у каждой libm свой. sqrt, floor, fabs,
# fmod, lround и подобные IEEE задаёт однозначно — они разрешены. fma
# тоже однозначна по стандарту, но там, где её нет в процессоре (x86
# без FMA), её считает libm — и не у всех верно.
LIBM = ('sin', 'cos', 'tan', 'exp', 'exp2', 'expm1', 'log', 'log2', 'log10', 'log1p',
        'pow', 'atan', 'atan2', 'asin', 'acos', 'sinh', 'cosh', 'tanh', 'asinh', 'acosh',
        'atanh', 'cbrt', 'hypot', 'erf', 'erfc', 'tgamma', 'lgamma', 'sincos', 'fma')
# Функции glm, которые сами зовут libm (тригонометрия поворотов и
# проекций).
GLM = LIBM + ('rotate', 'rotateX', 'rotateY', 'rotateZ', 'angleAxis', 'eulerAngles', 'slerp',
              'perspective', 'perspectiveFov', 'infinitePerspective', 'angle', 'axis',
              'orientedAngle', 'yaw', 'pitch', 'roll')
NAMES = '|'.join(LIBM)
PATTERNS = [
    # std::sin — и вызов, и адрес (&std::sin).
    re.compile(r'\bstd::(' + NAMES + r')f?\b'),
    # ::sinf( — глобальная функция C.
    re.compile(r'(?<![\w:])::(' + NAMES + r')f?\s*\('),
    # sin( без квалификатора (dmath::sin, x.sin, p->sin — не то).
    re.compile(r'(?<![\w:.>])(' + NAMES + r')f?\s*\('),
    re.compile(r'\bglm::(' + '|'.join(GLM) + r')\b'),
]
INCLUDE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.M)


# Число, к которому прилипает апостроф-разделитель: 1'000, 0xFF'FF, 1'000'000.
DIGITS = re.compile(r"(?<![\w.'])[0-9][0-9A-Fa-fxXbB.']*$")


def strip(text):
    """Комментарии, строки и символы — пробелами, переводы строк
    остаются: номер строки находки — настоящий. Апостроф между цифрами
    (1'000) — разделитель разрядов, а не начало символа."""
    out, i, n = [], 0, len(text)

    def blank(chunk):
        out.append(''.join('\n' if c == '\n' else ' ' for c in chunk))

    while i < n:
        c = text[i]
        if text.startswith('//', i):
            j = text.find('\n', i)
            j = n if j < 0 else j
            blank(text[i:j]); i = j
        elif text.startswith('/*', i):
            j = text.find('*/', i + 2)
            j = n if j < 0 else j + 2
            blank(text[i:j]); i = j
        elif c == "'" and i + 1 < n and text[i + 1].isalnum() and DIGITS.search(text[max(0, i - 40):i]):
            out.append(' '); i += 1          # разделитель разрядов
        elif c in '"\'':
            j = i + 1
            while j < n and text[j] != c and text[j] != '\n':
                j += 2 if text[j] == '\\' else 1
            j = min(n, j + 1)
            blank(text[i:j]); i = j
        else:
            out.append(c); i += 1
    return ''.join(out)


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
    files = gen + EXTRA + ['core/det_math.cpp']

    for rel in files:
        if not os.path.isfile(os.path.join(SRC, rel)):
            errors.append(f'{rel}: файла нет, а tools/worldhash/run.sh его собирает')
            continue
        if not prologue_ok(rel):
            errors.append(f'{rel}: первыми строками кода должны идти '
                          f'#include "../core/det_math.h" и STRICT_FP_BEGIN — до остальных включений')

    # Файлы генератора и наши заголовки, которые они включают (транзитивно).
    seen = set(f for f in EXTRA if os.path.isfile(os.path.join(SRC, f)))
    todo = [f for f in gen + ['core/det_math.cpp'] if os.path.isfile(os.path.join(SRC, f))]
    while todo:
        rel = todo.pop()
        if rel in seen:
            continue
        seen.add(rel)
        todo += [i for i in includes_of(rel) if i not in seen and i not in EXTRA]
    for rel in sorted(seen):
        if rel.startswith('core/det_math.'):
            continue
        text = strip(open(os.path.join(SRC, rel), encoding='utf-8').read())
        hits = {}
        for pat in PATTERNS:
            for m in pat.finditer(text):
                hits.setdefault(m.start(1), m)
        for _, m in sorted(hits.items()):
            line = text.count('\n', 0, m.start()) + 1
            errors.append(f'{rel}:{line}: {m.group(0).strip()} — функция libm в генераторе мира: '
                          f'у каждой платформы она своя; нужна dmath:: (core/det_math.h)')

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
