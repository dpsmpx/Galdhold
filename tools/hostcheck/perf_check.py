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

Такт мира и запись (аудит AA-готовности, PERF-005): правка, вдвое
удорожившая такт ИИ или запись, проходила зелёной — порог видел только
генерацию. Стенд — `tools/soak/run.sh --bench`: участник у начала пути,
40 жителей и 60 тварей вокруг (бой у деревни), 600 тактов сеанса и
пятнадцать записей мира; средний такт, p99 такта и запись — в долях
эталона, число тварей и жителей на замере — счётные (стенд тот же).
Такт тварей и жителей по отдельности — вид `sim`, допуск строже, до
SIM_SLACK: правка одной системы в такте целиком тонет (вдвое дороже
поиск угрозы у жителя — +25 % такта, +45 % такта жителей), а шум по
системам — до 20 % в одном прогоне, медиана трёх — меньше.

Кадр долгой сессии (PERF-005): `soak` без санитайзеров, две минуты
ходьбы по живому миру (потоковая загрузка, такт, правки, запись) —
средний кадр мира без рендера и его p99 в долях эталона, до
TIME_SLACK. Память сессии судит soak под санитайзерами (шаг hostcheck):
здесь — только кадр.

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
SIM_SLACK = 1.35     # такт системы на стенде: до 1.35 × опоры (шум до ~20 % в прогоне)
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


def sim_bench(first):
    """Стенд такта и записи: средний такт, p99, запись p50 (мс) и число
    тварей и жителей на замере. Первый прогон собирает soak его сценарием."""
    cmd = ([os.path.join(PROJ, 'tools', 'soak', 'run.sh'), '--bench'] if first
           else [os.path.join(PROJ, 'build', 'soak', 'soak'), '--bench'])
    out = run(cmd)
    c = re.search(r'на замере тварей (\d+), жителей (\d+)', out)
    t = re.search(r'такт средний ([\d.]+) мс p50 ([\d.]+) мс p99 ([\d.]+) мс; запись p50 ([\d.]+) мс', out)
    s = re.search(r'на такт твари ([\d.]+) мс, жители ([\d.]+) мс', out)
    if not c or not t or not s:
        print('✗ пороги производительности: soak --bench не напечатал строк стенда')
        sys.exit(1)
    return {'mobs': int(c.group(1)), 'npcs': int(c.group(2)), 'mean': float(t.group(1)),
            'p99': float(t.group(3)), 'save': float(t.group(4)),
            'mobs_ms': float(s.group(1)), 'npcs_ms': float(s.group(2))}


def soak_frames():
    """Кадр долгой сессии: средний и p99 кадра мира без рендера, мс.
    Программа собрана стендом (sim_bench). Свои приговоры soak (память,
    очередь) печатает в журнал — их судит прогон под санитайзерами."""
    r = subprocess.run([os.path.join(PROJ, 'build', 'soak', 'soak'), '--minutes', '2', '--quiet'],
                       cwd=PROJ, capture_output=True, text=True)
    out = r.stdout + r.stderr
    f = re.search(r'кадр мира \(без рендера\)\s+p50 ([\d.]+) мс, p99 ([\d.]+) мс', out)
    m = re.search(r'средний кадр\s+([\d.]+) мс', out)
    if not f or not m:
        print(f'✗ пороги производительности: soak — код {r.returncode}, нет строк о кадре')
        print('\n'.join('    ' + l for l in out.splitlines()[-12:]))
        sys.exit(1)
    for l in out.splitlines():
        if 'ПЛОХО' in l:
            print(f'  soak (для сведения, судит прогон под санитайзерами): {l.strip()}')
    return {'mean': float(m.group(1)), 'p99': float(f.group(2))}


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
    # Такт и запись — в эталонах машины, медиана трёх прогонов стенда:
    # один прогон на общем сервере бывает в полтора раза медленнее.
    sim = [sim_bench(i == 0) for i in range(RUNS)]
    med = lambda k: statistics.median(b[k] for b in sim)
    vals['tick_mean_per_calib'] = ('ratio', round(med('mean') / calib, 5) if calib > 0 else 0.0)
    vals['tick_p99_per_calib'] = ('ratio', round(med('p99') / calib, 5) if calib > 0 else 0.0)
    vals['save_p50_per_calib'] = ('ratio', round(med('save') / calib, 5) if calib > 0 else 0.0)
    vals['mobs_tick_per_calib'] = ('sim', round(med('mobs_ms') / calib, 6) if calib > 0 else 0.0)
    vals['npcs_tick_per_calib'] = ('sim', round(med('npcs_ms') / calib, 6) if calib > 0 else 0.0)
    frames = soak_frames()
    vals['frame_mean_per_calib'] = ('ratio', round(frames['mean'] / calib, 5) if calib > 0 else 0.0)
    vals['frame_p99_per_calib'] = ('ratio', round(frames['p99'] / calib, 5) if calib > 0 else 0.0)
    vals['stand_mobs'] = ('count', sim[0]['mobs'])
    vals['stand_npcs'] = ('count', sim[0]['npcs'])
    return vals, p50, p99, med('mean'), med('save')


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
    vals, p50, p99, tick, save = measure()
    if '--update' in sys.argv:
        with open(BUDGET, 'w', encoding='utf-8') as f:
            f.write('# Опора порогов производительности (tools/hostcheck/perf_check.py --update):\n'
                    '# имя, вид (count — точно ±5 %, ratio — доля, до 1.6 × опоры,\n'
                    '# sim — такт системы на стенде, до 1.35 × опоры), значение.\n')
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
        if kind == 'sim' and v > r * SIM_SLACK:
            bad.append(f'{name}: {v} против опоры {r:g} (допуск до ×{SIM_SLACK})')
    if bad:
        print('✗ пороги производительности:')
        for b in bad:
            print('    ' + b)
        print('    выросло намеренно — perf_check.py --update и сказать в коммите, почему')
        return 1
    print(f'✓ пороги производительности: {len(vals)} величин в допуске; генерация чанка '
          f'p50 {p50:.2f} мс, p99 {p99:.2f} мс, такт стенда {tick:.3f} мс, запись {save:.2f} мс '
          f'(на этой машине, для сведения)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
