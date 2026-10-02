#!/usr/bin/env python3
"""Не пускает в проект растровые изображения — текстуры, спрайты, иконки.

Вся графика VoxelRPG — воксели, палитра и шейдеры: в репозитории и в
APK нет ни одной картинки, иконка приложения векторная
(res/mipmap-*/ic_launcher*.xml), шрифт 5×7 — в коде (ui/font_data.h).
Проверка держит это правило и через полгода: картинку может принести
ассет, пример из библиотеки или зависимость сборки, и тогда в проекте
появляются тексели, которых в нём не должно быть.

Ловит по расширению и по сигнатуре содержимого — переименованный PNG
не проходит. Без ключей проверяет файлы репозитория: отслеживаемые
Git и новые, ещё не добавленные (кроме игнорируемых — третьих
сторонних библиотек и каталогов сборки). С ключом --apk — содержимое
собранных APK, с ключом --zip — архива сборки Windows
(tools/windows/build.sh): туда картинку может положить и зависимость
сборки, которой в репозитории нет.

Исключение — только записью в ALLOWED с причиной: правку видно в
истории, и решение о ней принимается осознанно.
"""
import os
import subprocess
import sys
import zipfile

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

# Путь (от корня репозитория или внутри APK) → почему он разрешён.
# Сейчас пусто, и так должно оставаться, пока нет веской причины.
# Снимки и обложки для магазинов в репозитории не хранятся — они
# загружаются в консоли площадок.
ALLOWED = {
}

EXTENSIONS = {
    'png', 'apng', 'jpg', 'jpeg', 'jpe', 'jfif', 'jp2', 'j2k', 'tga', 'bmp',
    'dib', 'gif', 'webp', 'psd', 'psb', 'xcf', 'kra', 'ora', 'dds', 'ktx',
    'ktx2', 'basis', 'crn', 'pvr', 'astc', 'pkm', 'exr', 'hdr', 'tif', 'tiff',
    'ico', 'icns', 'qoi', 'avif', 'heic', 'heif', 'jxl', 'pcx', 'ppm', 'pgm',
    'pbm', 'pnm', 'sgi',
}

SKIP_DIRS = ('third_party/', 'build/', '.git/', '.gradle/', 'app/build/', '.cxx/')

HEAD = 32  # байт начала файла хватает на любую сигнатуру ниже


def signature(head, size):
    """Формат растрового изображения по началу файла или None."""
    if head.startswith(b'\x89PNG\r\n\x1a\n'):
        return 'PNG'
    if head.startswith(b'\xff\xd8\xff'):
        return 'JPEG'
    if head.startswith((b'GIF87a', b'GIF89a')):
        return 'GIF'
    if head[:4] == b'RIFF' and head[8:12] == b'WEBP':
        return 'WebP'
    # «BM» — частое начало и у текста, поэтому BMP признаётся, только
    # если поле размера в заголовке совпадает с размером файла.
    if head[:2] == b'BM' and len(head) >= 6 and int.from_bytes(head[2:6], 'little') == size:
        return 'BMP'
    if head.startswith((b'II*\x00', b'MM\x00*')):
        return 'TIFF'
    if head.startswith(b'8BPS'):
        return 'PSD'
    if head.startswith(b'DDS '):
        return 'DDS'
    if head.startswith((b'\xabKTX 11\xbb', b'\xabKTX 20\xbb')):
        return 'KTX'
    if head.startswith(b'qoif'):
        return 'QOI'
    if head.startswith(b'\x76\x2f\x31\x01'):
        return 'OpenEXR'
    if head.startswith((b'#?RADIANCE', b'#?RGBE')):
        return 'Radiance HDR'
    if head.startswith(b'\x13\xab\xa1\x5c'):
        return 'ASTC'
    if head.startswith(b'PKM '):
        return 'PKM'
    if head.startswith(b'\xff\x0a') or head.startswith(b'\x00\x00\x00\x0cJXL \r\n\x87\n'):
        return 'JPEG XL'
    if head.startswith(b'\x00\x00\x00\x0cjP  \r\n\x87\n'):
        return 'JPEG 2000'
    if head[4:8] == b'ftyp' and head[8:12] in (b'avif', b'avis', b'heic', b'heix', b'mif1', b'msf1'):
        return 'AVIF/HEIF'
    return None


def verdict(path, head, size):
    """Почему файл — растровое изображение, или None."""
    ext = path.rsplit('.', 1)[-1].lower() if '.' in os.path.basename(path) else ''
    fmt = signature(head, size)
    if fmt:
        return f'содержимое — {fmt}' + ('' if ext in EXTENSIONS else f' под расширением «.{ext}»' if ext else ' без расширения')
    if ext in EXTENSIONS:
        return f'расширение «.{ext}»'
    return None


def repo_files():
    try:
        out = subprocess.run(['git', '-C', PROJ, 'ls-files', '-z', '--cached', '--others',
                              '--exclude-standard'], capture_output=True, check=True)
        return sorted({f for f in out.stdout.decode('utf-8', 'replace').split('\0') if f})
    except (OSError, subprocess.CalledProcessError):
        found = []
        for root, dirs, names in os.walk(PROJ):
            rel_root = os.path.relpath(root, PROJ)
            dirs[:] = [d for d in dirs
                       if not (os.path.normpath(os.path.join(rel_root, d)) + '/').startswith(SKIP_DIRS)]
            for n in names:
                found.append(os.path.normpath(os.path.join(rel_root, n)))
        return sorted(found)


def check_repo():
    errors, checked = [], 0
    for rel in repo_files():
        if rel.startswith(SKIP_DIRS):
            continue
        path = os.path.join(PROJ, rel)
        try:
            size = os.path.getsize(path)
            with open(path, 'rb') as f:
                head = f.read(HEAD)
        except OSError:
            continue  # удалён в рабочей копии, но ещё в индексе
        checked += 1
        why = verdict(rel, head, size)
        if why and rel not in ALLOWED:
            errors.append(f'{rel}: {why}')
    return errors, [], checked, 'файлов репозитория'


def check_archives(apks, kind):
    errors, broken, checked = [], [], 0
    for apk in apks:
        try:
            with zipfile.ZipFile(apk) as z:
                for info in z.infolist():
                    if info.is_dir():
                        continue
                    with z.open(info) as f:
                        head = f.read(HEAD)
                    checked += 1
                    why = verdict(info.filename, head, info.file_size)
                    if why and info.filename not in ALLOWED:
                        errors.append(f'{os.path.basename(apk)}: {info.filename}: {why}')
        except (OSError, zipfile.BadZipFile) as e:
            broken.append(f'{apk}: не открывается как {kind} ({e})')
    return errors, broken, checked, f'записей в {kind}'


def main(argv):
    if argv and argv[0] in ('--apk', '--zip'):
        kind = 'APK' if argv[0] == '--apk' else 'архиве'
        if len(argv) < 2:
            print(f'check_raster: после {argv[0]} нужен путь к файлу')
            return 2
        errors, broken, checked, what = check_archives(argv[1:], kind)
    elif argv:
        print(f'check_raster: неизвестный ключ {argv[0]} (есть --apk ФАЙЛ… и --zip ФАЙЛ…)')
        return 2
    else:
        errors, broken, checked, what = check_repo()
    if broken:
        print('✗ Проверить сборку нельзя:')
        for b in broken:
            print('    ' + b)
        return 1
    if errors:
        print('✗ Растровые изображения в проекте запрещены: графика — воксели, палитра и шейдеры.')
        for e in errors:
            print('    ' + e)
        print('  Убрать файл (и из истории, если он чужой), а если без него никак — '
              'записать путь и причину в ALLOWED (tools/hostcheck/check_raster.py).')
        return 1
    print(f'✓ растровых изображений нет ({what} проверено: {checked})')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
