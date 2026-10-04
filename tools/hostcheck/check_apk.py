#!/usr/bin/env python3
"""Проверка собранного APK (или AAB) игры и полигона — без Android SDK.

APK собирается в сессии только по запросу автора (CLAUDE.md), а
GitHub Actions, где раньше шли проверки APK, не используются (Р12).
Поэтому build_gradle.sh зовёт эту проверку сразу после сборки:

  * страницы памяти 16 КБ (требование Google Play для targetSdk 35+;
    обновления без них не публикуются с 1 февраля 2027 —
    developer.android.com/guide/practices/page-sizes, сверено
    4 октября 2026):
      - каждая .so — AArch64, сегменты LOAD выровнены не меньше чем
        на 16 КБ, конец GNU_RELRO — на границе 16 КБ;
      - в APK .so лежат несжатыми (extractNativeLibs="false") и данные
        каждой начинаются на границе 16 КБ внутри архива;
  * точка входа NativeActivity (ANativeActivity_onCreate) экспортирована
    главной библиотекой: без неё APK ставится и падает молча;
  * состав: нужные библиотеки, шейдеры, контент, уведомления
    лицензий; в релизе — ни одной лишней .so (слой проверки Vulkan —
    только в отладочном APK: он включается сам, если лежит в APK);
    в полигоне — ни библиотеки, ни контента, ни имени игры;
  * растровых изображений нет (check_raster.py --apk).

    python3 tools/hostcheck/check_apk.py APK… [--release]
    python3 tools/hostcheck/check_apk.py --self-test

Самопроверка собирает синтетические APK с ELF из байтов (компилятор не
нужен) и требует, чтобы каждая поломка ловилась; её зовёт шаг hostcheck
«Уровни Android API» (check_android_api.py).
"""
import io
import os
import re
import struct
import subprocess
import sys
import zipfile

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

PAGE_16K = 0x4000
EM_AARCH64 = 183
PT_LOAD = 1
PT_GNU_RELRO = 0x6474E552
SHT_DYNSYM = 11
ENTRY = 'ANativeActivity_onCreate'
ABI = 'arm64-v8a'
# Слой проверки Vulkan (vk/vk_context.cpp) — только в отладочном APK.
DEBUG_ONLY_LIBS = {'libVkLayer_khronos_validation.so'}
# Главная библиотека меньше этого — нативная сборка не отработала.
MIN_MAIN_LIB = 500_000

def shader_assets():
    """SPIR-V каждого шейдера из исходников (gradle/compile-shaders.gradle
    собирает их все, игре и полигону — из одного каталога)."""
    src = os.path.join(PROJ, 'app', 'src', 'main', 'cpp', 'shaders')
    return sorted('assets/shaders/%s.spv' % f for f in os.listdir(src)
                  if f.endswith(('.vert', '.frag')))


def packed_asset(name, is_dir):
    """Пакует ли AGP файл или каталог ассетов: шаблон ignoreAssetsPattern
    по умолчанию — !.svn:!.git:!.ds_store:!*.scc:.*:<dir>_*:!CVS:
    !thumbs.db:!picasa.ini:!*~ (без учёта регистра)."""
    n = name.lower()
    if n.startswith('.') or n.endswith(('.scc', '~')):
        return False
    if n in ('cvs', 'thumbs.db', 'picasa.ini'):
        return False
    return not (is_dir and n.startswith('_'))


def source_assets(*dirs):
    """Файлы каталогов assets.srcDirs — так они лежат в APK."""
    out = []
    for d in dirs:
        base = os.path.join(PROJ, d)
        for root, subdirs, files in os.walk(base):
            subdirs[:] = [s for s in subdirs if packed_asset(s, True)]
            out += ['assets/' + os.path.relpath(os.path.join(root, f), base).replace(os.sep, '/')
                    for f in files if packed_asset(f, False)]
    return sorted(out)


# Состав — из исходников, а не списком: APK без lang/ru.toml или без
# шейдера должен падать здесь, а не на телефоне.
KINDS = {
    'game': {
        'main': 'libnative-lib.so',
        'libs': {'libnative-lib.so', 'libc++_shared.so'},
        'assets': shader_assets() + source_assets('app/src/main/data', 'app/src/main/legal'),
        'forbid': [],
    },
    'polygon': {
        'main': 'libpolygon.so',
        'libs': {'libpolygon.so', 'libc++_shared.so'},
        'assets': shader_assets() + source_assets('polygon/data', 'app/src/main/legal'),
        # Полигон — движок без игры (Р1, Р5).
        'forbid': ['lib/%s/libnative-lib.so' % ABI, 'assets/content/items.toml'],
    },
}


# ------------------------------------------------------------- ELF

def elf_problems(name, data):
    """Что в .so не так для страниц 16 КБ; пустой список — всё хорошо."""
    if data[:4] != b'\x7fELF':
        return ['%s: не ELF' % name]
    if data[4] != 2 or data[5] != 1:
        return ['%s: не 64-битный little-endian ELF' % name]
    machine = struct.unpack_from('<H', data, 18)[0]
    if machine != EM_AARCH64:
        return ['%s: машина %d, а не AArch64' % (name, machine)]
    phoff = struct.unpack_from('<Q', data, 32)[0]
    phentsize, phnum = struct.unpack_from('<HH', data, 54)
    bad, aligns = [], []
    for i in range(phnum):
        p_type, _flags, _off, vaddr, _pa, _fsz, memsz, align = struct.unpack_from(
            '<IIQQQQQQ', data, phoff + i * phentsize)
        if p_type == PT_LOAD:
            aligns.append(align)
        elif p_type == PT_GNU_RELRO and (vaddr + memsz) % PAGE_16K:
            bad.append('%s: конец GNU_RELRO 0x%x не на границе 16 КБ'
                       ' (-Wl,-z,common-page-size=16384)' % (name, vaddr + memsz))
    if not aligns:
        bad.insert(0, '%s: нет сегментов LOAD' % name)
    wrong = sorted({a for a in aligns if a < PAGE_16K or a & (a - 1)})
    if wrong:
        bad.insert(0, '%s: сегменты LOAD выровнены на %s, нужно не меньше 0x4000 (16 КБ)'
                   % (name, ', '.join('0x%x' % a for a in wrong)))
    return bad


def exported(data, symbol):
    """Определён ли symbol в .dynsym."""
    shoff = struct.unpack_from('<Q', data, 40)[0]
    shentsize, shnum = struct.unpack_from('<HH', data, 58)
    secs = [struct.unpack_from('<IIQQQQIIQQ', data, shoff + i * shentsize)
            for i in range(shnum)]
    for _nm, sh_type, _fl, _addr, off, size, link, _info, _al, entsize in secs:
        if sh_type != SHT_DYNSYM or not entsize:
            continue
        stroff, strsize = secs[link][4], secs[link][5]
        strtab = data[stroff:stroff + strsize]
        for k in range(size // entsize):
            st_name, _info, _other, shndx = struct.unpack_from('<IBBH', data, off + k * entsize)
            end = strtab.find(b'\0', st_name)
            if strtab[st_name:end].decode('latin-1') == symbol and shndx != 0:
                return True
    return False


# ------------------------------------------------------------- архив

def data_offset(raw, info):
    """Где в архиве начинаются данные записи (локальный заголовок)."""
    n, m = struct.unpack_from('<HH', raw, info.header_offset + 26)
    return info.header_offset + 30 + n + m


def check(path, release=False, raster=True):
    """Список проблем архива; пустой — проверка пройдена."""
    raw = open(path, 'rb').read()
    zf = zipfile.ZipFile(io.BytesIO(raw))
    names = {i.filename: i for i in zf.infolist()}
    aab = path.endswith('.aab')
    root = 'base/' if aab else ''
    libdir = root + 'lib/'
    libs = {n: i for n, i in names.items() if n.startswith(libdir) and n.endswith('.so')}
    kind = 'polygon' if (libdir + ABI + '/libpolygon.so') in libs else 'game'
    spec = KINDS[kind]
    bad = []

    for n in libs:
        if not n.startswith(libdir + ABI + '/'):
            bad.append('%s: ABI кроме %s (abiFilters в build.gradle)' % (n, ABI))
    present = {os.path.basename(n) for n in libs}
    for lib in sorted(spec['libs'] - present):
        bad.append('нет lib/%s/%s' % (ABI, lib))
    extra = present - spec['libs'] - (set() if release else DEBUG_ONLY_LIBS)
    for lib in sorted(extra):
        why = ('слой проверки Vulkan — только в отладочном APK: в релизе он включился бы сам'
               if lib in DEBUG_ONLY_LIBS else
               'неизвестная библиотека — сторонняя зависимость без уведомления и записи в PROVENANCE?')
        bad.append('lib/%s/%s: %s' % (ABI, lib, why))

    for n, info in sorted(libs.items()):
        if not aab:
            if info.compress_type != zipfile.ZIP_STORED:
                bad.append('%s: сжата — система не загрузит её прямо из APK'
                           ' (extractNativeLibs="false", useLegacyPackaging = false)' % n)
            elif data_offset(raw, info) % PAGE_16K:
                bad.append('%s: данные в архиве на смещении 0x%x — не на границе 16 КБ'
                           ' (zipalign -P 16; AGP 8.5.1+ делает сам)' % (n, data_offset(raw, info)))
        data = zf.read(n)
        bad += elf_problems(n, data)
        if os.path.basename(n) == spec['main']:
            if len(data) < MIN_MAIN_LIB:
                bad.append('%s: %d байт — нативная сборка не отработала' % (n, len(data)))
            if data[:4] == b'\x7fELF' and not exported(data, ENTRY):
                bad.append('%s: нет %s — NativeActivity не найдёт точку входа'
                           ' (-u ANativeActivity_onCreate в CMake)' % (n, ENTRY))
            if kind == 'polygon' and game_name_refs(data):
                bad.append('%s: в библиотеке полигона имя игры — движок ссылается на Galdhold: %s'
                           % (n, game_name_refs(data)[0].decode('ascii')))

    for a in spec['assets']:
        if root + a not in names:
            bad.append('нет %s' % (root + a))
    for f in spec['forbid']:
        if root + f in names:
            bad.append('%s: в полигоне — часть игры' % (root + f))
    if (root + 'manifest/AndroidManifest.xml' if aab else 'AndroidManifest.xml') not in names:
        bad.append('нет AndroidManifest.xml')

    if raster:
        r = subprocess.run([sys.executable, os.path.join(PROJ, 'tools', 'hostcheck', 'check_raster.py'),
                            '--apk', path], capture_output=True, text=True)
        if r.returncode != 0:
            bad.append('растровые изображения: ' + (r.stdout + r.stderr).strip().replace('\n', '; '))
    return kind, bad


# Путь к исходнику — то, что вшивает __FILE__ (core/log.h,
# vk/vk_context.cpp). Другие строки с «/» — например, имя класса JNI
# com/dpsmpx/galdhold/… — это ссылка на игру, их не пропускать.
SOURCE_PATH = re.compile(rb'/\S*\.(?:c|cc|cpp|h|hpp|inl)$')


def game_name_refs(data):
    """Строки библиотеки с именем игры, кроме путей к исходникам: клон в
    каталоге `Galdhold/` не должен давать ложный провал."""
    return [s for s in re.findall(rb'[\x20-\x7e]{4,}', data)
            if b'galdhold' in s.lower() and not SOURCE_PATH.search(s)]


# ------------------------------------------------------------- самопроверка

def fake_elf(load_align=PAGE_16K, relro_end_ok=True, with_entry=True, machine=EM_AARCH64, pad=0,
             tail=b''):
    """Наименьший ELF, который читает check: заголовок, LOAD×2,
    GNU_RELRO и .dynsym с .dynstr."""
    strtab = b'\0' + ENTRY.encode() + b'\0'
    sym0 = b'\0' * 24
    sym1 = struct.pack('<IBBHQQ', 1, 0x12, 0, 1 if with_entry else 0, 0x1000, 4)
    phoff, phnum = 64, 3
    body_off = phoff + phnum * 56
    dynsym_off = body_off
    dynstr_off = dynsym_off + 48
    shoff = (dynstr_off + len(strtab) + 7) // 8 * 8
    relro_end = 0x8000 if relro_end_ok else 0x7000
    ph = (struct.pack('<IIQQQQQQ', PT_LOAD, 5, 0, 0, 0, 0x1000, 0x1000, load_align) +
          struct.pack('<IIQQQQQQ', PT_LOAD, 6, 0, 0x4000, 0x4000, 0x100, 0x4000, load_align) +
          struct.pack('<IIQQQQQQ', PT_GNU_RELRO, 4, 0, 0x4000, 0x4000, 0x100, relro_end - 0x4000, 1))
    sh = (struct.pack('<IIQQQQIIQQ', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0) +
          struct.pack('<IIQQQQIIQQ', 0, SHT_DYNSYM, 2, 0, dynsym_off, 48, 2, 1, 8, 24) +
          struct.pack('<IIQQQQIIQQ', 0, 3, 2, 0, dynstr_off, len(strtab), 0, 0, 1, 0))
    head = (b'\x7fELF' + bytes([2, 1, 1, 0]) + b'\0' * 8 +
            struct.pack('<HHIQQQIHHHHHH', 3, machine, 1, 0, phoff, shoff, 0, 64, 56, phnum, 64, 3, 0))
    out = head + ph + sym0 + sym1 + strtab
    out += b'\0' * (shoff - len(out)) + sh
    return out + b'\0' * pad + tail


def fake_apk(path, kind='game', libs=None, align=PAGE_16K, compress=False, assets=None):
    spec = KINDS[kind]
    big = MIN_MAIN_LIB + 1024
    libs = libs if libs is not None else {
        l: fake_elf(pad=big if l == spec['main'] else 0) for l in spec['libs']}
    assets = spec['assets'] if assets is None else assets
    with zipfile.ZipFile(path, 'w') as zf:
        zf.writestr('AndroidManifest.xml', b'\3\0\x08\0')
        for a in assets:
            zf.writestr(a, b'x')
        for lib, data in sorted(libs.items()):
            name = 'lib/%s/%s' % (ABI, lib)
            info = zipfile.ZipInfo(name)
            info.compress_type = zipfile.ZIP_DEFLATED if compress else zipfile.ZIP_STORED
            if not compress:
                # Набивка в поле extra — как у zipalign (id 0xD935).
                start = zf.fp.tell() + 30 + len(name)
                need = (-start - 4) % align
                if align < PAGE_16K and (start + 4 + need) % PAGE_16K == 0:
                    need += align   # случай «не на границе 16 КБ» — наверняка
                info.extra = struct.pack('<HH', 0xD935, need) + b'\0' * need
            zf.writestr(info, data)


def self_test():
    """Каждая поломка ловится; (всё ли так, сколько случаев). Временные
    APK — в каталоге, который убирается: самопроверку зовёт каждый
    hostcheck."""
    import tempfile
    with tempfile.TemporaryDirectory(prefix='check_apk-') as d:
        return _self_test(d)


def _self_test(d):
    cases = []

    def case(title, expect_ok, needle='', release=False, **kw):
        p = os.path.join(d, '%d.apk' % len(cases))
        fake_apk(p, **kw)
        _kind, bad = check(p, release=release, raster=False)
        ok = (not bad) if expect_ok else any(needle in b for b in bad)
        cases.append((title, ok, bad))

    g = KINDS['game']
    big = MIN_MAIN_LIB + 1024
    case('исправный APK игры проходит', True)
    case('исправный APK полигона проходит', True, kind='polygon')
    case('LOAD на 4 КБ ловится', False, 'выровнены на 0x1000',
         libs={'libnative-lib.so': fake_elf(load_align=0x1000, pad=big),
               'libc++_shared.so': fake_elf()})
    case('конец RELRO не на 16 КБ ловится', False, 'GNU_RELRO',
         libs={'libnative-lib.so': fake_elf(pad=big), 'libc++_shared.so': fake_elf(relro_end_ok=False)})
    case('не AArch64 ловится', False, 'не AArch64',
         libs={'libnative-lib.so': fake_elf(machine=62, pad=big), 'libc++_shared.so': fake_elf()})
    case('сжатая .so ловится', False, 'сжата', compress=True)
    case('.so не на границе 16 КБ в архиве ловится', False, 'не на границе 16 КБ', align=0x1000)
    case('нет точки входа — ловится', False, ENTRY,
         libs={'libnative-lib.so': fake_elf(with_entry=False, pad=big), 'libc++_shared.so': fake_elf()})
    case('слой проверки Vulkan в релизе ловится', False, 'слой проверки', release=True,
         libs={**{l: fake_elf(pad=big if l == g['main'] else 0) for l in g['libs']},
               'libVkLayer_khronos_validation.so': fake_elf()})
    case('слой проверки Vulkan в отладочном — можно', True,
         libs={**{l: fake_elf(pad=big if l == g['main'] else 0) for l in g['libs']},
               'libVkLayer_khronos_validation.so': fake_elf()})
    case('неизвестная .so ловится', False, 'неизвестная библиотека',
         libs={**{l: fake_elf(pad=big if l == g['main'] else 0) for l in g['libs']},
               'libfoo.so': fake_elf()})
    case('нет шейдера — ловится', False, 'voxel.vert.spv',
         assets=[a for a in g['assets'] if not a.endswith('/voxel.vert.spv')])
    case('нет перевода — ловится', False, 'lang/ru.toml',
         assets=[a for a in g['assets'] if not a.endswith('/lang/ru.toml')])
    case('игра в полигоне ловится', False, 'часть игры', kind='polygon',
         assets=KINDS['polygon']['assets'] + ['assets/content/items.toml'])
    p_big = MIN_MAIN_LIB + 1024
    case('имя игры в библиотеке полигона ловится', False, 'имя игры', kind='polygon',
         libs={'libpolygon.so': fake_elf(pad=p_big, tail=b'\0Galdhold\0'),
               'libc++_shared.so': fake_elf()})
    case('путь клона с именем игры в полигоне — можно', True, kind='polygon',
         libs={'libpolygon.so': fake_elf(pad=p_big, tail=b'\0/home/a/Galdhold/app/src/main/cpp/src/core/log.cpp\0'),
               'libc++_shared.so': fake_elf()})
    case('класс JNI игры в полигоне ловится', False, 'имя игры', kind='polygon',
         libs={'libpolygon.so': fake_elf(pad=p_big, tail=b'\0com/dpsmpx/galdhold/MainActivity\0'),
               'libc++_shared.so': fake_elf()})

    failed = [c for c in cases if not c[1]]
    for title, ok, bad in cases:
        if not ok:
            print('  ✗ самопроверка check_apk: %s — %s' % (title, '; '.join(bad) or 'проблем не найдено'))
    return not failed, len(cases)


def main(argv):
    if '--self-test' in argv:
        ok, n = self_test()
        if ok:
            print('✓ проверка APK: самопроверка — %d случаев, каждая поломка ловится' % n)
        return 0 if ok else 1
    release = '--release' in argv
    paths = [a for a in argv if not a.startswith('--')]
    if not paths:
        print(__doc__)
        return 2
    rc = 0
    for p in paths:
        kind, bad = check(p, release=release)
        if bad:
            rc = 1
            print('✗ %s (%s%s):' % (p, kind, ', релиз' if release else ''))
            for b in bad:
                print('    ' + b)
        else:
            print('✓ %s (%s%s): .so AArch64 на страницах 16 КБ и несжатые на границе 16 КБ,'
                  ' точка входа, шейдеры, контент, уведомления лицензий; лишнего нет'
                  % (p, kind, ', релиз' if release else ''))
    return rc


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
