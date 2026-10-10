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
версии растёт: ГГГГММДД·100 + N. Сам gradle здесь не запускается —
долго и без SDK не выйдет; его вычисление сверено на сборке APK.
"""
import datetime
import os
import re
import subprocess
import sys

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CMAKE_SCRIPT = os.path.join(PROJ, 'app', 'src', 'main', 'cpp', 'cmake', 'version.cmake')
GRADLE = os.path.join(PROJ, 'app', 'build.gradle')

# Аргументы git, общие для обоих мест: без них правило разошлось бы.
SHARED = ['--date=format-local:%Y-%m-%d', "'rev-list', '--count'", '00:00:00 +0000',
          "'--is-shallow-repository'"]
CMAKE_SHARED = ['--date=format-local:%Y-%m-%d', 'rev-list --count', '00:00:00 +0000',
                '--is-shallow-repository', 'TZ=UTC0']


def git(*args, env=None):
    r = subprocess.run(['git', '-C', PROJ, *args], capture_output=True, text=True, env=env)
    if r.returncode != 0:
        sys.exit(f'check_version: git {" ".join(args)}: {r.stderr.strip()}')
    return r.stdout.strip()


def reference():
    """Версия по правилу — независимо от CMake и gradle: по времени коммитов."""
    head_ts = int(git('log', '-1', '--format=%ct', 'HEAD'))
    day = datetime.datetime.fromtimestamp(head_ts, datetime.timezone.utc).date()
    start = datetime.datetime(day.year, day.month, day.day, tzinfo=datetime.timezone.utc).timestamp()
    n = sum(1 for ts in git('log', '--format=%ct', 'HEAD').split() if int(ts) >= start)
    return f'{day:%Y.%m.%d}.{n}', day.year * 1000000 + day.month * 10000 + day.day * 100 + n


def main():
    bad = []
    if git('rev-parse', '--is-shallow-repository') == 'true':
        print('  --   версия: история git неполная — сверка пропущена (git fetch --unshallow)')
        return 0
    want_name, want_code = reference()

    r = subprocess.run(['cmake', f'-DSRC={PROJ}', '-P', CMAKE_SCRIPT], capture_output=True, text=True)
    got = r.stdout.split()
    if r.returncode != 0 or len(got) != 2:
        bad.append(f'cmake -P version.cmake не посчитал версию: {(r.stderr or r.stdout).strip()}')
    elif got != [want_name, str(want_code)]:
        bad.append(f'CMake считает {got[0]} ({got[1]}), а по правилу — {want_name} ({want_code})')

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

    if bad:
        for b in bad:
            print(f'  НЕТ  версия: {b}')
        return 1
    print(f'  ok   версия {want_name} (код {want_code}): CMake и gradle считают её по одному правилу')
    return 0


if __name__ == '__main__':
    sys.exit(main())
