#!/usr/bin/env python3
"""Пороги производительности (docs/audits/TESTING_AUDIT.md, §3, п. 5).

    tools/hostcheck/perf_check.py            — замерить и сверить с бюджетом
    tools/hostcheck/perf_check.py --update   — замерить и записать опору

Регрессию скорости коммит до сих пор не валил: генерацию чанка мерили
`tools/worldmap --stats` и `bench` только руками. Здесь — те же замеры
шагом hostcheck, но так, чтобы шум общего сервера их не ронял:

  * счётные величины — точно, с малым допуском: растений на чанк,
    вершин и квадов меша чанка полигона. Они не шумят, а растут, когда
    вырос объём работы: лишняя трава в каждом чанке, мешер, переставший
    сливать грани;
  * время — не в миллисекундах, а в долях: типичный чанк (p50) — в
    долях эталонной работы на той же машине в том же прогоне
    (perf_calib.c, медиана пяти), редкий (p99) — в долях типичного;
    бюджет — опора с запасом TIME_SLACK. Машина вдвое медленнее —
    эталон тоже вдвое медленнее, доля та же.

Опора — tools/hostcheck/perf_budget.tsv: имя, вид (count | ratio),
значение. Выросло намеренно (больше растений по задаче, другой мешер) —
снять заново с --update и сказать в коммите, почему.
"""
import os
import re
import statistics
import subprocess
import sys

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BUDGET = os.path.join(PROJ, 'tools', 'hostcheck', 'perf_budget.tsv')

COUNT_TOL = 0.05     # счётные величины: ±5 %
TIME_SLACK = 1.6     # время: до 1.6 × опоры (шум общего сервера)
RUNS = 3             # замер времени — медиана трёх прогонов


def run(cmd, **kw):
    r = subprocess.run(cmd, cwd=PROJ, capture_output=True, text=True, **kw)
    if r.returncode != 0:
        print(f'✗ пороги производительности: {" ".join(cmd[:2])} — код {r.returncode}')
        print('\n'.join('    ' + l for l in (r.stdout + r.stderr).splitlines()[-12:]))
        sys.exit(1)
    return r.stdout


def worldmap_stats():
    """Генерация чанков игры: p50, p99 и растения на чанк. Программа
    собрана заранее (measure)."""
    out = run([os.path.join(PROJ, 'build', 'worldmap', 'worldmap'), '--seed', '1', '--stats',
               '--px', '256', '--scale', '4', '--layer', 'none', '--chunks', '300'])
    m = re.search(r'чанк: колонки p50 ([\d.]+) мс; целиком p50 ([\d.]+)\s+p95 ([\d.]+)\s+p99 ([\d.]+)', out)
    f = re.search(r'растения: на чанк p50 (\d+)\s+p95 (\d+)\s+max (\d+), в среднем (\d+)', out)
    if not m or not f:
        print('✗ пороги производительности: worldmap --stats не напечатал строк о чанках')
        sys.exit(1)
    return {'p50': float(m.group(2)), 'p99': float(m.group(4)), 'flora_avg': int(f.group(4)),
            'flora_p95': int(f.group(2))}


def polygon_mesh():
    """Меш чанка полигона: квадов, вершин, индексов — счётные."""
    out = run([os.path.join(PROJ, 'polygon', 'run.sh'), '--bench', 'вершин'])
    m = re.search(r'\(квадов (\d+), вершин (\d+), индексов (\d+)\)', out)
    if not m:
        print('✗ пороги производительности: polygon --bench не напечатал размер меша')
        sys.exit(1)
    return {'mesh_quads': int(m.group(1)), 'mesh_verts': int(m.group(2))}


def calibrate():
    """Эталон скорости машины, мс: медиана пяти прогонов perf_calib.c."""
    out_dir = os.path.join(PROJ, 'build', 'perf')
    os.makedirs(out_dir, exist_ok=True)
    exe = os.path.join(out_dir, 'perf_calib')
    run([os.environ.get('CC', 'clang'), '-O2', '-o', exe,
         os.path.join(PROJ, 'tools', 'hostcheck', 'perf_calib.c')])
    return statistics.median(float(run([exe]).split()[0]) for _ in range(5))


def measure():
    vals = {}
    # Сборка worldmap — его сценарием, один раз; замеры — готовой программой.
    run([os.path.join(PROJ, 'tools', 'worldmap', 'run.sh'), '--px', '16', '--layer', 'none'])
    stats = [worldmap_stats() for _ in range(RUNS)]
    # Эталон — p50 генерации: та же работа, что и p99, только типичная.
    # Доля p99 к p50 не зависит от скорости машины, а растёт, когда
    # дорогими стали редкие чанки (реки, деревни, горы).
    p50 = statistics.median(s['p50'] for s in stats)
    p99 = statistics.median(s['p99'] for s in stats)
    calib = calibrate()
    vals['chunk_p99_to_p50'] = ('ratio', round(p99 / p50, 3) if p50 > 0 else 0.0)
    # Типичный чанк в эталонах машины: растёт, когда дороже стала вся
    # генерация, а не только редкие чанки.
    vals['chunk_p50_per_calib'] = ('ratio', round(p50 / calib, 4) if calib > 0 else 0.0)
    vals['flora_per_chunk'] = ('count', stats[0]['flora_avg'])
    vals['flora_per_chunk_p95'] = ('count', stats[0]['flora_p95'])
    mesh = polygon_mesh()
    vals['mesh_quads'] = ('count', mesh['mesh_quads'])
    vals['mesh_verts'] = ('count', mesh['mesh_verts'])
    return vals, p50, p99


def load():
    ref = {}
    if not os.path.exists(BUDGET):
        return ref
    for line in open(BUDGET, encoding='utf-8'):
        if not line.strip() or line.startswith('#'):
            continue
        name, kind, value = line.rstrip('\n').split('\t')[:3]
        ref[name] = (kind, float(value))
    return ref


def main():
    vals, p50, p99 = measure()
    if '--update' in sys.argv:
        with open(BUDGET, 'w', encoding='utf-8') as f:
            f.write('# Опора порогов производительности (tools/hostcheck/perf_check.py --update):\n'
                    '# имя, вид (count — точно ±5 %, ratio — доля, до 1.6 × опоры), значение.\n')
            for name, (kind, v) in sorted(vals.items()):
                f.write(f'{name}\t{kind}\t{v}\n')
        print(f'✓ пороги производительности: опора записана ({len(vals)} величин)')
        return 0
    ref = load()
    bad = []
    for name, (kind, v) in sorted(vals.items()):
        if name not in ref:
            bad.append(f'{name}: нет опоры — tools/hostcheck/perf_check.py --update')
            continue
        r = ref[name][1]
        if kind == 'count' and r > 0 and abs(v - r) / r > COUNT_TOL:
            bad.append(f'{name}: {v} против опоры {r:g} (допуск ±{COUNT_TOL:.0%})')
        if kind == 'ratio' and v > r * TIME_SLACK:
            bad.append(f'{name}: {v} против опоры {r:g} (допуск до ×{TIME_SLACK})')
    if bad:
        print('✗ пороги производительности:')
        for b in bad:
            print('    ' + b)
        print('    выросло намеренно — perf_check.py --update и сказать в коммите, почему')
        return 1
    print(f'✓ пороги производительности: {len(vals)} величин в допуске; генерация чанка '
          f'p50 {p50:.2f} мс, p99 {p99:.2f} мс (на этой машине, для сведения)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
