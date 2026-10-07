#!/usr/bin/env python3
"""Опорные кадры: сцена × погода × время суток × уровень графики.

    tools/vkcheck/refs.py            — снять все кадры и сверить с опорой
    tools/vkcheck/refs.py --update   — снять и записать опору заново
    tools/vkcheck/refs.py --only лес — только кадры, в чьём имени есть
                                       подстрока (можно несколько)

Кадр рисует vkcheck — настоящий Vulkan на lavapipe со слоем проверки,
теми же шейдерами и тем же конвейером, что у игры. Опора — не картинка,
а подпись кадра числами (растровых картинок в репозитории нет,
CLAUDE.md): средние цвета клеток сетки GRID_W × GRID_H, средняя яркость
и доля подробностей (точек, заметно отличных от соседа справа). Так же
проект проверяет картинку и в остальных шагах: числа устойчивы к смене
версии Mesa, где побайтовое сличение ломалось бы
(docs/audits/TESTING_AUDIT.md, §2, п. 3).

Допуск — на клетку: каждый канал не дальше CELL_TOL от опоры; до
CELL_OUTLIERS клеток кадра — до 2 × CELL_TOL (капли дождя и края
листвы на границе клетки); яркость — не дальше LUMA_TOL; подробности —
не дальше DETAIL_TOL. Выход за допуск — провал с именем кадра, худшей
клеткой и командой, которой его посмотреть.

Опора — tools/vkcheck/refs.tsv. Картинка поменялась намеренно (шейдер,
палитра, генерация мира, пресет) — снять заново с --update и в коммите
сказать, что и почему поменялось: строки опоры, которые сдвинулись,
видны в разнице коммита.

Набор кадров — попарный: сцена (3) × погода (2) × время суток (3) ×
уровень графики (3) — 54 сочетания, полностью это шесть минут на
lavapipe (кадр — 5–6 секунд, почти всё — генерация мира). Поэтому —
ортогональная таблица L9: девять кадров, в которых встречается каждая
пара значений любых двух осей, как в переборе настроек «Полировки
шрифтов и настроек» (попарно — большие пространства), и два
обязательных рискованных сочетания: ночь с дождём на «высоком» (капли
после неба в темноте) и ночь на «низком» (самый тёмный кадр).
Около трёх минут.
"""
import os
import subprocess
import sys

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
VK = os.path.join(PROJ, 'build', 'vkcheck')
REFS = os.path.join(PROJ, 'tools', 'vkcheck', 'refs.tsv')
OUT = os.path.join(PROJ, 'build', 'vkcheck', 'refs')

W, H = 320, 180
GRID_W, GRID_H = 8, 5
CELL_TOL = 14          # 0..255 на канал
CELL_OUTLIERS = 3      # клеток до 2 × CELL_TOL
LUMA_TOL = 6.0
DETAIL_TOL = 0.06

# Сцены — места мира по умолчанию (зерно vkcheck), разные по
# содержанию кадра: край деревни с домами, лес, снежный склон с горой.
# Камера — как глаз игрока; дальность — 6 чанков ради времени.
SCENES = {
    'деревня': ['--pos', '-40', '60', '--yaw', '2.4', '--pitch', '-0.18'],
    'лес':     ['--pos', '120', '40', '--yaw', '2.4', '--pitch', '-0.18'],
    'снега':   ['--pos', '300', '-200', '--yaw', '2.4', '--pitch', '-0.18'],
}
WEATHER = {
    'ясно':  ['--cloud', '0.10'],
    'дождь': ['--cloud', '0.85', '--rain', '0.80', '--precip', 'rain'],
}
TIMES = {
    'день':  '0.40',
    'закат': '0.76',
    'ночь':  '0.05',
}
LEVELS = ['low', 'medium', 'high']

# Ортогональная таблица L9 (3^4): строки — (сцена, время, уровень,
# погода); третье значение погоды — снова «ясно».
L9 = [(0, 0, 0, 0), (0, 1, 1, 1), (0, 2, 2, 2), (1, 0, 1, 2), (1, 1, 2, 0),
      (1, 2, 0, 1), (2, 0, 2, 1), (2, 1, 0, 2), (2, 2, 1, 0)]
# Обязательные рискованные: (сцена, время, уровень, погода).
RISKY = [(1, 2, 2, 1), (0, 2, 0, 0)]


def frames():
    scenes, times, weather = list(SCENES), list(TIMES), list(WEATHER)
    seen = set()
    for s, ti, lv, w in L9 + RISKY:
        s_, t_, l_, w_ = scenes[s], times[ti], LEVELS[lv], weather[w % len(weather)]
        name = f'{s_}/{w_}/{t_}/{l_}'
        if name in seen:
            continue
        seen.add(name)
        args = (['--size', str(W), str(H), '--sky', '1', '--viewdist', '6', '--time', TIMES[t_],
                 '--preset', l_] + SCENES[s_] + WEATHER[w_])
        yield name, args


def read_ppm(path):
    with open(path, 'rb') as f:
        data = f.read()
    # P6\n<w> <h>\n255\n<байты>
    parts, i = [], 0
    while len(parts) < 4:
        while data[i:i + 1].isspace():
            i += 1
        j = i
        while not data[j:j + 1].isspace():
            j += 1
        parts.append(data[i:j])
        i = j
    i += 1
    if parts[0] != b'P6' or parts[3] != b'255':
        raise ValueError(f'{path}: не P6/255')
    w, h = int(parts[1]), int(parts[2])
    return w, h, data[i:i + w * h * 3]


def signature(path):
    w, h, px = read_ppm(path)
    sums = [[0, 0, 0, 0] for _ in range(GRID_W * GRID_H)]
    luma = 0.0
    detail = 0
    for y in range(h):
        gy = y * GRID_H // h
        row = y * w * 3
        prev = None
        for x in range(w):
            o = row + x * 3
            r, g, b = px[o], px[o + 1], px[o + 2]
            c = sums[gy * GRID_W + x * GRID_W // w]
            c[0] += r; c[1] += g; c[2] += b; c[3] += 1
            luma += 0.2126 * r + 0.7152 * g + 0.0722 * b
            if prev is not None and abs(r - prev[0]) + abs(g - prev[1]) + abs(b - prev[2]) > 24:
                detail += 1
            prev = (r, g, b)
    cells = []
    for c in sums:
        n = max(1, c[3])
        cells += [round(c[0] / n), round(c[1] / n), round(c[2] / n)]
    return {'luma': round(luma / (w * h), 2), 'detail': round(detail / (w * h), 4), 'cells': cells}


def load_refs():
    refs = {}
    if not os.path.exists(REFS):
        return refs
    for line in open(REFS, encoding='utf-8'):
        if not line.strip() or line.startswith('#'):
            continue
        name, luma, detail, cells = line.rstrip('\n').split('\t')
        refs[name] = {'luma': float(luma), 'detail': float(detail),
                      'cells': [int(v) for v in cells.split(',')]}
    return refs


def save_refs(sigs):
    with open(REFS, 'w', encoding='utf-8') as f:
        f.write('# Опорные кадры (tools/vkcheck/refs.py): имя, средняя яркость, доля подробностей,\n'
                f'# средние цвета клеток {GRID_W}×{GRID_H} (R,G,B по строкам). Пишет refs.py --update.\n')
        for name in sorted(sigs):
            s = sigs[name]
            f.write(f'{name}\t{s["luma"]}\t{s["detail"]}\t{",".join(str(v) for v in s["cells"])}\n')


def compare(sig, ref):
    """Список нарушений допуска; пусто — в допуске."""
    bad = []
    if abs(sig['luma'] - ref['luma']) > LUMA_TOL:
        bad.append(f'яркость {sig["luma"]} против {ref["luma"]}')
    if abs(sig['detail'] - ref['detail']) > DETAIL_TOL:
        bad.append(f'подробности {sig["detail"]} против {ref["detail"]}')
    if len(sig['cells']) != len(ref['cells']):
        return bad + ['другая сетка — опору снять заново']
    worst, worst_at, outliers = 0, 0, 0
    for k in range(0, len(sig['cells']), 3):
        d = max(abs(sig['cells'][k + c] - ref['cells'][k + c]) for c in range(3))
        at = k // 3
        if d > worst:
            worst, worst_at = d, at
        if d > 2 * CELL_TOL:
            bad.append(f'клетка {at % GRID_W},{at // GRID_W}: разница {d} > {2 * CELL_TOL}')
        elif d > CELL_TOL:
            outliers += 1
    if outliers > CELL_OUTLIERS:
        bad.append(f'{outliers} клеток дальше {CELL_TOL} (допустимо {CELL_OUTLIERS}); худшая — '
                   f'{worst_at % GRID_W},{worst_at // GRID_W}: {worst}')
    return bad


def main():
    update = '--update' in sys.argv
    only = []
    argv = sys.argv[1:]
    for i, a in enumerate(argv):
        if a == '--only' and i + 1 < len(argv):
            only.append(argv[i + 1])
    todo = [(n, a) for n, a in frames() if not only or any(o in n for o in only)]
    os.makedirs(OUT, exist_ok=True)

    # Сборка vkcheck и первый кадр — его сценарием (он же знает драйвер);
    # остальные — готовой программой, без проверок свежести на каждый кадр.
    first = subprocess.run([os.path.join(PROJ, 'tools', 'vkcheck', 'run.sh'), '--size', '16', '16'],
                           capture_output=True, text=True)
    if first.returncode != 0:
        print('✗ опорные кадры: vkcheck не собрался или не нарисовал кадр:')
        print('\n'.join('    ' + l for l in (first.stdout + first.stderr).splitlines()[-15:]))
        return 1
    env = dict(os.environ)
    if 'VK_ICD_FILENAMES' not in env:
        for icd in ('/usr/share/vulkan/icd.d/lvp_icd.json', '/usr/share/vulkan/icd.d/lvp_icd.x86_64.json'):
            if os.path.exists(icd):
                env['VK_ICD_FILENAMES'] = icd
                break

    refs = load_refs()
    sigs = dict(refs) if update and only else {}
    fails, missing = [], []
    for name, args in todo:
        ppm = os.path.join(OUT, name.replace('/', '_') + '.ppm')
        cmd = [os.path.join(VK, 'vkcheck'), '--out', ppm, '--assets', os.path.join(VK, 'assets'),
               '--debug-assets', os.path.join(VK, 'assets')] + args
        r = subprocess.run(cmd, cwd=PROJ, env=env, capture_output=True, text=True)
        log = r.stdout + r.stderr
        if r.returncode != 0 or '[слой]' in log:
            print(f'✗ опорный кадр {name}: vkcheck — код {r.returncode}')
            print('\n'.join('    ' + l for l in log.splitlines()[-10:]))
            return 1
        sig = signature(ppm)
        sigs[name] = sig
        if update:
            continue
        ref = refs.get(name)
        if ref is None:
            missing.append(name)
            continue
        bad = compare(sig, ref)
        if bad:
            fails.append((name, args, bad))

    if update:
        save_refs(sigs)
        print(f'✓ опорные кадры: записано {len(todo)} в {os.path.relpath(REFS, PROJ)}')
        return 0
    if missing:
        print(f'✗ опорные кадры: нет опоры для {len(missing)} кадров ({", ".join(missing[:4])}…) — '
              'снять: tools/vkcheck/refs.py --update')
        return 1
    if fails:
        print(f'✗ опорные кадры: {len(fails)} из {len(todo)} вышли за допуск:')
        for name, args, bad in fails[:12]:
            print(f'    {name}: {"; ".join(bad)}')
            print(f'      посмотреть: tools/vkcheck/run.sh {" ".join(args)}  (build/vkcheck/frame.png)')
        print('    картинка поменялась намеренно — tools/vkcheck/refs.py --update и сказать в коммите, почему')
        return 1
    print(f'✓ опорные кадры: {len(todo)} в допуске (попарно: сцены {len(SCENES)}, погода '
          f'{len(WEATHER)}, время {len(TIMES)}, графика {len(LEVELS)}; рискованных {len(RISKY)})')
    return 0


if __name__ == '__main__':
    sys.exit(main())
