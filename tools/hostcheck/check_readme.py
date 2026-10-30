#!/usr/bin/env python3
"""README: то, что считается само, — к каждому вливанию в main.

README пишет автор (CLAUDE.md, «README.md»); этот скрипт меняет в нём
только факты, которые выводятся из проекта, — каждый на своём месте, по
образцу строки, без меток в тексте:

| что | откуда |
|---|---|
| значок и строка «N тысяч строк собственного кода (M — C++)» | файлы в git вне third_party/ |
| значок и строка «N автоматическими проверками (движка, игры, полигона)» | журнал последнего зелёного полного hostcheck этого коммита или его предка |
| значок «Android N+», «NDK N» в «Технологиях», «платформа N, NDK x.y.z и CMake x.y.z» | app/build.gradle |
| репозиторий в `git clone …` и корень дерева «Структура проекта» | владелец — из адреса origin, имя — `rootProject.name` в settings.gradle |
| блок готовности | check_progress.py |

Собственный код — C++ (.cpp .h .hpp .c), шейдеры, Python и оболочка,
Java и Kotlin, сборка (CMakeLists.txt, .cmake, .gradle) и контент TOML.

Без ключей — проверка: что в README устарело (код возврата 1). С ключом
--write — переписать. Зовётся перед каждым вливанием в main, после
зелёного полного hostcheck (CLAUDE.md, «Не терять работу между
сессиями»; docs/PROCESS.md, «Вливание в main»). Образец не нашёлся —
ошибка: значит, автор переписал строку, и скрипт надо поправить, а не
молча пропустить.
"""
import glob
import os
import re
import subprocess
import sys

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
README = os.path.join(PROJ, 'README.md')
GRADLE = os.path.join(PROJ, 'app', 'build.gradle')
LOGS = os.path.join(PROJ, 'build', 'logs')

CPP = ('.cpp', '.h', '.hpp', '.c')
OTHER = ('.vert', '.frag', '.comp', '.glsl', '.py', '.sh', '.java', '.kt', '.cmake', '.gradle',
         '.toml')
# Версия Android по minSdk.
ANDROID = {21: '5.0', 23: '6.0', 24: '7.0', 26: '8.0', 28: '9', 29: '10', 30: '11', 31: '12',
           33: '13', 34: '14', 35: '15', 36: '16'}


def git(*args):
    # Пути — как есть, без кавычек и \-escape: иначе документ с кириллицей
    # в имени («ROADMAP/Подземелье….md») не кончается на .md.
    r = subprocess.run(['git', '-C', PROJ, '-c', 'core.quotepath=off', *args],
                       capture_output=True, text=True)
    return r.stdout.strip() if r.returncode == 0 else None


def thousands(n):
    """«167 тысяч», «154 тысячи», «181 тысяча»."""
    if n % 10 == 1 and n % 100 != 11:
        return f'{n} тысяча'
    if 2 <= n % 10 <= 4 and not 12 <= n % 100 <= 14:
        return f'{n} тысячи'
    return f'{n} тысяч'


def about_thousands(n):
    """После «около» — родительный: «около 167 тысяч», «около 181 тысячи»."""
    if n % 10 == 1 and n % 100 != 11:
        return f'{n} тысячи'
    return f'{n} тысяч'


def by_checks(n):
    """«покрыта 5857 автоматическими проверками», «… 5851 автоматической проверкой»."""
    if n % 10 == 1 and n % 100 != 11:
        return 'автоматической проверкой'
    return 'автоматическими проверками'


def lines_of_code():
    files = (git('ls-files') or '').split('\n')
    cpp = other = 0
    for f in files:
        if not f or f.startswith('third_party/'):
            continue
        name = os.path.basename(f)
        if not (f.endswith(CPP) or f.endswith(OTHER) or name == 'CMakeLists.txt'):
            continue
        path = os.path.join(PROJ, f)
        if not os.path.isfile(path):
            continue
        with open(path, 'rb') as fh:
            n = fh.read().count(b'\n')
        if f.endswith(CPP):
            cpp += n
        else:
            other += n
    return cpp + other, cpp


def green_full_run():
    """Счёт проверок зелёного полного hostcheck этого коммита.

    Годится журнал build/logs/hostcheck-<коммит>-<время>.log (не -dirty
    и не -last): прогон hostcheck.sh без ключей (`run.sh --ci` — DP Verify, Р21,
    зовёт его через brief.py), с кодом 0, без
    правок дерева посреди прогона (brief.py пишет это в журнал), на
    HEAD — или на коммите, после которого менялись одни документы .md
    (сам README перед вливанием). Нужны итоги движка, игры и полигона
    на GPU; журнал без них пропускается. Из годных — последний.

    Полный прогон по частям (`run.sh --ci --part 1…5`, поручение автора
    28 октября 2026, docs/PROCESS.md) годится так же: пять зелёных
    журналов «brief: ключи — --part N» одного коммита; итоги движка,
    игры и полигона — в части 1.
    """
    head = git('rev-parse', 'HEAD')
    best = None
    parts = {}   # коммит → {часть: (время, итоги части 1 или None)}
    for path in glob.glob(os.path.join(LOGS, 'hostcheck-*.log')):
        m = re.match(r'hostcheck-([0-9a-f]+)-(\d{8}-\d{6})\.log$', os.path.basename(path))
        if not m:
            continue   # -dirty и -last не годятся
        text = open(path, encoding='utf-8', errors='replace').read().rstrip('\n')
        k = re.match(r'brief: ключи — (нет|--part ([1-5]))\n', text)
        if not k or not text.endswith('brief: код возврата 0'):
            continue
        if 'brief: дерево менялось во время прогона' in text:
            continue
        sha = git('rev-parse', m.group(1))
        if sha is None:
            continue
        if sha != head:
            changed = git('diff', '--name-only', sha, head)
            if changed is None or any(not f.endswith('.md') for f in changed.split('\n') if f):
                continue
        engine = game = polygon = 0
        step = ''
        for line in text.split('\n'):
            if line.startswith('==> '):
                step = line[4:].rstrip('.')
            t = re.search(r'итог: (\d+) из (\d+) проверок', line)
            if t and step == 'Проверки движка':
                engine = int(t.group(2))
            elif t and step == 'Тесты':
                game = int(t.group(2))
            p = re.match(r'✓ полигон: (\d+) из (\d+) проверок', line)
            if p and step.startswith('Полигон: кадры настоящим Vulkan'):
                polygon = int(p.group(2))
        counts = (engine, game, polygon) if engine and game and polygon else None
        if k.group(2):
            part = int(k.group(2))
            if part == 1 and counts is None:
                continue
            have = parts.setdefault(sha, {})
            if part not in have or m.group(2) > have[part][0]:
                have[part] = (m.group(2), counts)
            continue
        if counts is None:
            continue
        if best is None or m.group(2) > best[0]:
            best = (m.group(2), sha[:7], *counts)
    for sha, have in parts.items():
        if sorted(have) != [1, 2, 3, 4, 5]:
            continue
        stamp = max(t for t, _ in have.values())
        if best is None or stamp > best[0]:
            best = (stamp, sha[:7], *have[1][1])
    if best is None:
        sys.exit('check_readme: нет журнала зелёного полного hostcheck этого коммита (без '
                 'ключей или все пять частей --part, без правок посреди прогона; '
                 'build/logs/hostcheck-<коммит>-….log) — сначала ./tools/hostcheck/run.sh --ci '
                 '(или --ci --part 1…5), дерево во время прогона не трогать')
    return best[1:]


def gradle():
    text = open(GRADLE, encoding='utf-8').read()
    def one(pattern):
        m = re.search(pattern, text)
        if not m:
            sys.exit(f'check_readme: в app/build.gradle нет {pattern}')
        return m.group(1)
    return {
        'compileSdk': one(r'compileSdk\s+(\d+)'),
        'minSdk': int(one(r'minSdk\s+(\d+)')),
        'ndk': one(r"ndkVersion\s+'([\d.]+)'"),
        'cmake': one(r'cmake\s*\{[^}]*version\s+"([\d.]+)"'),
    }


def repo():
    """owner/имя. Имя — не из origin: репозиторий переименован в имя игры
    (Р20, Galdhold), а клон, сделанный по прежнему адресу, — например,
    облачной сессии — так и держит в origin старое имя, и GitHub его
    молча перенаправляет. Имя проекта одно — rootProject.name."""
    url = git('remote', 'get-url', 'origin') or ''
    m = re.search(r'github\.com[/:]([^/]+)/[^/]+?(?:\.git)?/?$', url)
    if not m:
        sys.exit(f'check_readme: адрес origin не на GitHub: {url}')
    with open(os.path.join(PROJ, 'settings.gradle'), encoding='utf-8') as f:
        n = re.search(r'rootProject\.name\s*=\s*["\']([^"\']+)["\']', f.read())
    if not n:
        sys.exit('check_readme: в settings.gradle нет rootProject.name')
    return f'{m.group(1)}/{n.group(1)}'


def fields():
    """(название, образец, замена) — замена получает match и даёт текст."""
    total, cpp = lines_of_code()
    sha, engine, game, polygon = green_full_run()
    checks = engine + game + polygon
    g = gradle()
    android = ANDROID.get(g['minSdk'])
    if android is None:
        sys.exit(f'check_readme: minSdk {g["minSdk"]} — допиши версию Android в ANDROID')
    slug = repo()
    name = slug.split('/')[1]
    tk, ck = round(total / 1000), round(cpp / 1000)
    print(f'check_readme: строк {total} (C++ {cpp}); проверок {checks} — движка {engine}, '
          f'игры {game}, полигона {polygon} (hostcheck {sha}); Android {android}+, NDK '
          f'{g["ndk"]}, SDK {g["compileSdk"]}, CMake {g["cmake"]}; репозиторий {slug}')
    return [
        ('значок строк', r'(img\.shields\.io/badge/lines-)\d+(k-)', lambda m: f'{m[1]}{tk}{m[2]}'),
        ('значок проверок', r'(img\.shields\.io/badge/checks-)\d+(-)', lambda m: f'{m[1]}{checks}{m[2]}'),
        ('значок Android', r'(img\.shields\.io/badge/Android-)[\d.]+(%2B-)',
         lambda m: f'{m[1]}{android}{m[2]}'),
        ('NDK в «Технологиях»', r'(на Android — NDK )\d+', lambda m: f'{m[1]}{g["ndk"].split(".")[0]}'),
        ('строки кода', r'(Около )\d+ тысяч[аи]?(\s+строк собственного кода\s+вместе с инструментами'
                        r'\s+и проверками \()\d+ тысяч[аи]?( — C\+\+\))',
         lambda m: f'{m[1]}{about_thousands(tk)}{m[2]}{thousands(ck)}{m[3]}'),
        ('число проверок', r'(покрыта \*\*)\d+ автоматическ(?:ими проверками|ой проверкой)(\*\* \('
                           r'`tools/hostcheck/run\.sh`:(?:\s|>)+)\d+( — движка, )\d+( — игры, )\d+'
                           r'( — полигона\))',
         lambda m: f'{m[1]}{checks} {by_checks(checks)}{m[2]}{engine}{m[3]}{game}{m[4]}{polygon}{m[5]}'),
        ('требования SDK', r'(Android SDK: платформа )\d+(, NDK `)[\d.]+(` и CMake )[\d.]+',
         lambda m: f'{m[1]}{g["compileSdk"]}{m[2]}{g["ndk"]}{m[3]}{g["cmake"]}'),
        # «gh release download … -R» в README больше нет: строку убрал автор
        # (решения 12 октября 2026, dc53b0f0) — образец ушёл вместе с ней.
        ('клонирование', r'(git clone https://github\.com/)[\w.-]+/[\w.-]+?(\.git\ncd )[\w.-]+',
         lambda m: f'{m[1]}{slug}{m[2]}{name}'),
        ('корень дерева проекта', r'(## Структура проекта\n\n```\n)[\w.-]+(/\n)',
         lambda m: f'{m[1]}{name}{m[2]}'),
    ]


def main():
    write = '--write' in sys.argv
    text = open(README, encoding='utf-8').read()
    new = text
    for title, pattern, repl in fields():
        new, n = re.subn(pattern, repl, new)
        if n == 0:
            sys.exit(f'check_readme: в README не нашлось «{title}» по образцу — строку '
                     'переписали; поправить образец в tools/hostcheck/check_readme.py')
    stale = new != text
    if write and stale:
        open(README, 'w', encoding='utf-8').write(new)
        print('check_readme: README.md обновлён')
    # Блок готовности — у check_progress.py, тем же ключом.
    args = [sys.executable, os.path.join(PROJ, 'tools', 'hostcheck', 'check_progress.py')]
    progress = subprocess.run(args + (['--write'] if write else []))
    if write:
        return progress.returncode
    if stale:
        print('check_readme: README устарел — обновить: python3 tools/hostcheck/check_readme.py --write')
        return 1
    if progress.returncode == 0:
        print('  ok   README: числа, версии и адреса — по проекту')
    return progress.returncode


if __name__ == '__main__':
    sys.exit(main())
