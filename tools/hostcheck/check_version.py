#!/usr/bin/env python3
"""Версия игры — одна у APK, программы Windows и главного экрана.

Правило — CLAUDE.md, «Версия игры» (поручение автора 8 октября 2026):
ГГГГ.ММ.ДД.N, день — дата коммита HEAD по UTC, N — сколько коммитов
истории HEAD сделано в этот день. Считают его два места:

- app/src/main/cpp/cmake/version.cmake — версия в игре (build_sha.h) и
  ресурс версии программы Windows;
- app/build.gradle — versionName и versionCode APK.

Проверка: (1) версия по CMake равна версии, посчитанной здесь по тому
же правилу; (2) gradle зовёт git теми же командами, что CMake, и
versionName и versionCode берёт из них, а не пишет руками; (3) код
версии растёт: ГГГГММДД·100 + N; (4) самопроверка на временной
истории git с известной версией — полной и неполных (git clone
--depth): CMake считает её и там, где все коммиты дня HEAD есть, и
отказывает, где их может не хватать. Сам gradle здесь не запускается —
долго и без SDK не выйдет; его вычисление сверено на сборке APK.

Рабочая копия с неполной историей, где коммитов дня может не хватать:
номер не сверяется, но CMake обязан отказать так же; остальное
проверяется всегда.
"""
import datetime
import os
import re
import subprocess
import sys
import tempfile

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CMAKE_SCRIPT = os.path.join(PROJ, 'app', 'src', 'main', 'cpp', 'cmake', 'version.cmake')
GRADLE = os.path.join(PROJ, 'app', 'build.gradle')

# Аргументы git, общие для обоих мест: без них правило разошлось бы.
SHARED = ['--date=format-local:%Y-%m-%d', "'rev-list', '--count'", '00:00:00 +0000',
          "'--is-shallow-repository'", "'--max-parents=0'"]
CMAKE_SHARED = ['--date=format-local:%Y-%m-%d', 'rev-list --count', '00:00:00 +0000',
                '--is-shallow-repository', '--max-parents=0', 'TZ=UTC0']


def git(*args, repo=PROJ, env=None):
    r = subprocess.run(['git', '-C', repo, *args], capture_output=True, text=True, env=env)
    if r.returncode != 0:
        sys.exit(f'check_version: git {" ".join(args)}: {r.stderr.strip()}')
    return r.stdout.strip()


def reference(repo=PROJ, env=None):
    """Версия по правилу — независимо от CMake и gradle: по времени
    коммитов. None — история неполная, и на её границе (файл shallow)
    лежит коммит истории HEAD не старше начала дня: коммитов дня в ней
    может не хватать."""
    head_ts = int(git('log', '-1', '--format=%ct', 'HEAD', repo=repo, env=env))
    day = datetime.datetime.fromtimestamp(head_ts, datetime.timezone.utc).date()
    start = datetime.datetime(day.year, day.month, day.day, tzinfo=datetime.timezone.utc).timestamp()
    history = [line.split() for line in git('log', '--format=%H %ct', 'HEAD', repo=repo, env=env).splitlines()]
    if git('rev-parse', '--is-shallow-repository', repo=repo, env=env) == 'true':
        shallow = os.path.join(repo, git('rev-parse', '--git-path', 'shallow', repo=repo, env=env))
        with open(shallow, encoding='ascii') as f:
            cut = set(f.read().split())
        if any(h in cut and int(ts) >= start for h, ts in history):
            return None
    n = sum(1 for _h, ts in history if int(ts) >= start)
    return f'{day:%Y.%m.%d}.{n}', day.year * 1000000 + day.month * 10000 + day.day * 100 + n


def by_cmake(repo, env=None):
    """(имя, код) по version.cmake — или None и что он сказал."""
    r = subprocess.run(['cmake', f'-DSRC={repo}', '-P', CMAKE_SCRIPT],
                       capture_output=True, text=True, env=env)
    got = r.stdout.split()
    if r.returncode != 0 or len(got) != 2:
        said = ' '.join((r.stderr or r.stdout).split())
        m = re.search(r'версия: .*?(?= Call Stack|$)', said)
        return None, m.group(0) if m else said
    return (got[0], int(got[1])), ''


def self_test():
    """Список расхождений на временных историях git с известной версией.
    Каталог убирается: самопроверку зовёт каждый hostcheck."""
    # Своё окружение git: ни настроек пользователя (подпись коммитов,
    # хуки), ни GIT_DIR из вызвавшего — иначе коммиты ушли бы в проект.
    # Пояс +9: день HEAD по нему — уже 9-е, правило — по UTC.
    env = {k: v for k, v in os.environ.items() if not k.startswith('GIT_')}
    env.update(GIT_CONFIG_NOSYSTEM='1', GIT_CONFIG_GLOBAL=os.devnull, TZ='JST-9',
               GIT_AUTHOR_NAME='check_version', GIT_AUTHOR_EMAIL='check_version@localhost',
               GIT_COMMITTER_NAME='check_version', GIT_COMMITTER_EMAIL='check_version@localhost')
    with tempfile.TemporaryDirectory(prefix='check_version-') as d:
        src = os.path.join(d, 'src')
        os.mkdir(src)

        def g(*args, date=None):
            e = dict(env, GIT_AUTHOR_DATE=date, GIT_COMMITTER_DATE=date) if date else env
            git(*args, repo=src, env=e)

        def commit(msg, date):
            g('commit', '-q', '--allow-empty', '-m', msg, date=date)

        # a1 — b1 — b2 — d1 — d2 — d3 — m (HEAD)
        #                       \— s1 —/
        # День HEAD — 8 октября по UTC, его коммиты — d1, d2, d3, s1, m:
        # 2026.10.08.5. b2 — последняя секунда 7-го по UTC (по поясу +3
        # уже 8-е), d1 — ровно полночь 8-го. s1 — во второй ветке слияния:
        # счёт идёт по всей истории HEAD, не только по первым родителям.
        g('init', '-q', '-b', 'main')
        commit('a1', '2026-10-06T10:00:00+00:00')
        commit('b1', '2026-10-07T10:00:00+00:00')
        commit('b2', '2026-10-08T02:59:59+03:00')
        commit('d1', '2026-10-08T00:00:00+00:00')
        commit('d2', '2026-10-08T05:00:00+00:00')
        g('checkout', '-q', '-b', 'side')
        commit('s1', '2026-10-08T06:00:00+00:00')
        g('checkout', '-q', 'main')
        commit('d3', '2026-10-08T07:00:00+00:00')
        g('merge', '-q', '--no-ff', '-m', 'm', 'side', date='2026-10-08T20:00:00+00:00')

        hashes = dict(reversed(line.split(' ', 1)) for line in
                      git('log', '--all', '--format=%H %s', repo=src, env=env).splitlines())
        bad = []

        def clone(depth, edge):
            # Граница клона — там, где ждали: иначе поменялся сам git
            # (что значит --depth), и расхождение ниже было бы не про код.
            dst = os.path.join(d, f'depth{depth}')
            git('clone', '-q', '--depth', str(depth), 'file://' + src, dst, repo=d, env=env)
            shallow = os.path.join(dst, git('rev-parse', '--git-path', 'shallow', repo=dst, env=env))
            with open(shallow, encoding='ascii') as f:
                cut = set(f.read().split())
            if hashes[edge] not in cut:
                bad.append(f'самопроверка: граница --depth {depth} — не {edge}, как ждали '
                           f'(поменялся git?) — случай не проверен')
                return None
            return dst

        full = ('2026.10.08.5', 2026100805)
        cases = [
            ('полная история', src, full),
            # граница — b2, на секунду старше полуночи: все коммиты дня есть
            ('неполная, граница — до начала дня (--depth 5)', clone(5, 'b2'), full),
            # граница — d1, ровно полночь: его родителей не видно
            ('неполная, граница — первый коммит дня (--depth 4)', clone(4, 'd1'), None),
            ('неполная, граница — сам HEAD (--depth 1)', clone(1, 'm'), None),
        ]

        def shown(v):
            return f'{v[0]} ({v[1]})' if v else 'отказ'

        for title, repo, want in cases:
            if repo is None:
                continue
            ref = reference(repo, env)
            if ref != want:
                bad.append(f'самопроверка, {title}: по правилу — {shown(ref)}, а ждали {shown(want)}')
            got, said = by_cmake(repo, env)
            if want is None:
                if got is not None or 'неполная' not in said:
                    bad.append(f'самопроверка, {title}: CMake не отказал из-за неполной истории '
                               f'({shown(got) if got else said})')
            elif got != want:
                bad.append(f'самопроверка, {title}: CMake — {shown(got) if got else said}, '
                           f'а ждали {shown(want)}')
        return bad, len(cases)


def main():
    bad = []
    cm = open(CMAKE_SCRIPT, encoding='utf-8').read()
    for s in CMAKE_SHARED:
        if s not in cm:
            bad.append(f'version.cmake: нет «{s}»')
    gr = open(GRADLE, encoding='utf-8').read()
    for s in SHARED:
        if s not in gr:
            bad.append(f'app/build.gradle: git зовётся не так, как в version.cmake — нет «{s}»')
    if "put('TZ', 'UTC0')" not in gr:
        bad.append('app/build.gradle: дата коммита — не по UTC (TZ=UTC0)')
    if not re.search(r'versionCode\s+gitVersion\.code\b', gr) or \
       not re.search(r'versionName\s+gitVersion\.name\b', gr):
        bad.append('app/build.gradle: versionName и versionCode — не из gitVersion')
    if '* 100 + n' not in gr:
        bad.append('app/build.gradle: versionCode — не ГГГГММДД·100 + N')

    # Сбой git во временной истории — одна строка, а не обрыв шага:
    # текстовые проверки выше уже сделаны.
    try:
        st_bad, cases = self_test()
        bad += st_bad
    except SystemExit as e:
        bad.append(f'самопроверка не выполнилась: {e}')
        cases = 0

    want = reference()
    got, said = by_cmake(PROJ)
    if want is None:
        if got is not None:
            bad.append(f'CMake считает {got[0]} ({got[1]}), хотя коммитов дня в неполной истории '
                       f'может не хватать')
        elif 'неполная' not in said:
            bad.append(f'cmake -P version.cmake отказал не из-за неполной истории: {said}')
    elif got is None:
        bad.append(f'cmake -P version.cmake не посчитал версию: {said}')
    elif got != want:
        bad.append(f'CMake считает {got[0]} ({got[1]}), а по правилу — {want[0]} ({want[1]})')

    if bad:
        for b in bad:
            print(f'  НЕТ  версия: {b}')
        return 1
    if want is None:
        # Строка «==> … пропущена» — её показывает и короткий итог
        # (brief.py): иначе пропуск сверки выглядел бы зелёным.
        print('==> Версия игры: сверка номера пропущена — неполная история git (git fetch --unshallow)')
        print('  --   версия: в неполной истории git может не хватать коммитов дня — номер не сверен, '
              'CMake отказывает так же (git fetch --unshallow); gradle и самопроверка '
              f'({cases} истории) — ok')
        return 0
    print(f'  ok   версия {want[0]} (код {want[1]}): CMake и gradle считают её по одному правилу; '
          f'самопроверка — {cases} истории, полная и неполные')
    return 0


if __name__ == '__main__':
    sys.exit(main())
