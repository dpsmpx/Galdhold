#!/usr/bin/env python3
"""README: то, что считается само, — к каждому вливанию в main.

README пишет автор (CLAUDE.md, «README.md»); этот скрипт меняет в нём
только факты, которые выводятся из проекта, — каждый на своём месте, по
образцу строки, без меток в тексте:

| что | откуда |
|---|---|
| значок и строка «N тысяч строк собственного кода (M — C++)» | файлы в git вне third_party/ |
| значок и строка «N автоматическими проверками (движка, игры, полигона)» | журнал последнего зелёного полного hostcheck этого коммита или его предка |
| значок «Android N+», «NDK N», «платформа N, NDK x.y.z и CMake x.y.z» | app/build.gradle |
| репозиторий в `gh release download -R …` и `git clone …` | адрес origin |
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
    r = subprocess.run(['git', '-C', PROJ, *args], capture_output=True, text=True)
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
    """Счёт проверок последнего зелёного полного hostcheck: коммит этот
    или его предок (журнал без -dirty, последняя строка — код 0)."""
    head = git('rev-parse', 'HEAD')
    best = None
    for path in glob.glob(os.path.join(LOGS, 'hostcheck-*.log')):
        m = re.match(r'hostcheck-([0-9a-f]+)-\d{8}-\d{6}\.log$', os.path.basename(path))
        if not m:
            continue   # -dirty и -last не годятся
        text = open(path, encoding='utf-8', errors='replace').read().rstrip('\n')
        if not text.endswith('brief: код возврата 0'):
            continue
        sha = git('rev-parse', m.group(1))
        if not sha or subprocess.run(['git', '-C', PROJ, 'merge-base', '--is-ancestor', sha, head]
                                     ).returncode != 0:
            continue
        # Ближайший к HEAD: у кого меньше коммитов до него.
        dist = int(git('rev-list', '--count', f'{sha}..{head}') or 0)
        if best is None or dist < best[0]:
            best = (dist, sha[:7], text)
    if best is None:
        sys.exit('check_readme: нет журнала зелёного полного hostcheck этого коммита или его '
                 'предка (build/logs/hostcheck-<коммит>-….log) — сначала '
                 './tools/hostcheck/run.sh --brief')
    _, sha, text = best
    engine = game = polygon = 0
    step = ''
    for line in text.split('\n'):
        if line.startswith('==> '):
            step = line[4:].rstrip('.')
        m = re.search(r'итог: (\d+) из (\d+) проверок', line)
        if m and step == 'Проверки движка':
            engine = int(m.group(2))
        elif m and step == 'Тесты':
            game = int(m.group(2))
        m = re.match(r'✓ полигон: (\d+) из (\d+) проверок', line)
        if m:
            polygon = max(polygon, int(m.group(2)))
    if not (engine and game and polygon):
        sys.exit(f'check_readme: в журнале hostcheck {sha} нет итогов движка, игры или полигона')
    return sha, engine, game, polygon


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
    url = git('remote', 'get-url', 'origin') or ''
    m = re.search(r'github\.com[/:]([^/]+/[^/.]+?)(?:\.git)?/?$', url)
    if not m:
        sys.exit(f'check_readme: адрес origin не на GitHub: {url}')
    return m.group(1)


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
        ('число проверок', r'(покрыта \*\*)\d+( автоматическими проверками\*\* \(`tools/hostcheck/'
                           r'run\.sh`:(?:\s|>)+)\d+( — движка, )\d+( — игры, )\d+( — полигона\))',
         lambda m: f'{m[1]}{checks}{m[2]}{engine}{m[3]}{game}{m[4]}{polygon}{m[5]}'),
        ('NDK APK', r'(Этот APK собран gradle с NDK )\d+', lambda m: f'{m[1]}{g["ndk"].split(".")[0]}'),
        ('требования SDK', r'(Android SDK: платформа )\d+(, NDK `)[\d.]+(` и CMake )[\d.]+',
         lambda m: f'{m[1]}{g["compileSdk"]}{m[2]}{g["ndk"]}{m[3]}{g["cmake"]}'),
        ('репозиторий релиза', r'(gh release download latest-apk -R )[\w.-]+/[\w.-]+',
         lambda m: f'{m[1]}{slug}'),
        ('клонирование', r'(git clone https://github\.com/)[\w.-]+/[\w.-]+?(\.git\ncd )[\w.-]+',
         lambda m: f'{m[1]}{slug}{m[2]}{name}'),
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
