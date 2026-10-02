#!/usr/bin/env python3
"""Сверяет уведомления сторонних лицензий с тем, что лежит в сборке.

MIT требует, чтобы текст уведомления шёл со всеми копиями, Apache 2.0 —
копию лицензии вместе с объектной формой. Уведомления лежат в
app/src/main/legal/THIRD_PARTY_NOTICES.txt и попадают в каждый APK
(docs/audits/PROTECTION_AUDIT.md, §3.4). Проверка ловит три вещи:

  * новая зависимость в third_party/ без уведомления — каталог, которого
    нет в таблице ниже, роняет проверку: добавить его текст в файл
    уведомлений и строку в таблицу;
  * компонент NDK или набора сборки Windows (android_native_app_glue,
    libc++_shared, рантайм MinGW-w64, winpthreads) без уведомления;
  * текст лицензии в файле уведомлений разошёлся с тем, что лежит у
    самой зависимости (новая версия поменяла строку об авторских
    правах).
"""
import os
import re
import sys

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
NOTICES = os.path.join(PROJ, 'app', 'src', 'main', 'legal', 'THIRD_PARTY_NOTICES.txt')
TP = os.path.join(PROJ, 'third_party')

# Каталог third_party → заголовок раздела в уведомлениях и файлы
# лицензии у самой зависимости, текст которых обязан совпасть.
THIRD_PARTY = {
    'glm': ('GLM — https://github.com/g-truc/glm', [('glm/copying.txt', 'The MIT License')]),
    'entt': ('EnTT — https://github.com/skypjack/entt', [('entt/LICENSE', None)]),
    'tomlplusplus': ('toml++ — https://github.com/marzer/tomlplusplus', [('tomlplusplus/LICENSE', None)]),
    'Vulkan-Headers': ('Vulkan-Headers — https://github.com/KhronosGroup/Vulkan-Headers',
                       [('Vulkan-Headers/LICENSES/MIT.txt', None),
                        ('Vulkan-Headers/LICENSES/Apache-2.0.txt', None)]),
    'SDL': ('SDL3 — https://www.libsdl.org', [('SDL/LICENSE.txt', None)]),
    # Сборка Windows (tools/windows/build.sh): на Android и Linux zlib
    # системная, а в Windows входит в программу.
    'zlib': ('zlib — https://zlib.net', [('zlib/LICENSE', None)]),
}
# Временные каталоги получения зависимостей.
IGNORED = {'entt-src'}

# Компоненты NDK: признак в сборке → заголовок раздела.
NDK = [
    (os.path.join('app', 'src', 'main', 'cpp', 'CMakeLists.txt'), 'android_native_app_glue',
     'android_native_app_glue — Android NDK'),
    (os.path.join('app', 'build.gradle'), 'c++_shared', 'LLVM libc++ — https://libcxx.llvm.org'),
    (os.path.join('polygon', 'android', 'build.gradle'), 'c++_shared', 'LLVM libc++ — https://libcxx.llvm.org'),
    # Набор сборки Windows: рантайм MinGW-w64 и winpthreads входят в
    # программу статически.
    (os.path.join('tools', 'windows', 'toolchain.cmake'), 'x86_64-w64-mingw32',
     'MinGW-w64 runtime — https://www.mingw-w64.org'),
    (os.path.join('tools', 'windows', 'toolchain.cmake'), 'x86_64-w64-mingw32',
     'winpthreads — https://www.mingw-w64.org'),
]


def norm(text):
    return re.sub(r'\s+', ' ', text).strip()


def main():
    errors = []
    if not os.path.isfile(NOTICES):
        print('✗ нет файла уведомлений сторонних лицензий: ' + os.path.relpath(NOTICES, PROJ))
        return 1
    notices = open(NOTICES, encoding='utf-8').read()
    flat = norm(notices)

    if os.path.isdir(TP):
        for name in sorted(os.listdir(TP)):
            path = os.path.join(TP, name)
            if not os.path.isdir(path) or name in IGNORED or name.startswith('.'):
                continue
            if name not in THIRD_PARTY:
                errors.append(f'third_party/{name}: новая зависимость без уведомления — добавить её '
                              f'лицензию в THIRD_PARTY_NOTICES.txt и строку в check_notices.py')

    for name, (title, files) in THIRD_PARTY.items():
        if title not in notices:
            errors.append(f'{name}: в уведомлениях нет раздела «{title}»')
            continue
        for rel, start in files:
            src = os.path.join(TP, rel)
            if not os.path.isfile(src):
                continue  # зависимость не получена в этом прогоне — сверять не с чем
            text = open(src, encoding='utf-8', errors='replace').read()
            if start is not None:
                i = text.find(start)
                text = text[i:] if i >= 0 else text
            if norm(text) not in flat:
                errors.append(f'third_party/{rel}: текст лицензии не совпадает с уведомлениями — '
                              f'обновить раздел «{title}»')

    for rel, marker, title in NDK:
        path = os.path.join(PROJ, rel)
        if os.path.isfile(path) and marker in open(path, encoding='utf-8').read() and title not in notices:
            errors.append(f'{rel} использует {marker}, а в уведомлениях нет раздела «{title}»')

    if 'Apache License' not in notices or 'Version 2.0, January 2004' not in notices:
        errors.append('в уведомлениях нет полного текста Apache License 2.0')

    if errors:
        print('✗ Уведомления сторонних лицензий:')
        for e in errors:
            print('    ' + e)
        return 1
    print('✓ уведомления сторонних лицензий покрывают все зависимости сборки')
    return 0


if __name__ == '__main__':
    sys.exit(main())
