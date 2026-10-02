#!/usr/bin/env python3
"""Список функций vulkan-1.dll для библиотеки импорта (сборка Windows).

Движок зовёт функции Vulkan напрямую, и на Windows их даёт загрузчик
vulkan-1.dll. Библиотеки импорта к нему у MinGW нет; её делает
llvm-dlltool из .def-файла, а .def — этот сценарий из заголовков
Vulkan-Headers. Импорт — отложенный (tools/desktop/CMakeLists.txt).

В список идут только функции ядра 1.0 и 1.1 (движок просит 1.1) и
расширений окна (surface, swapchain, win32_surface): их загрузчик
экспортирует всегда. Функция за их пределами — например, расширение,
которое надо брать через vkGetInstanceProcAddr, — тогда не слинкуется,
и это видно при сборке, а не у игрока при запуске.

    vulkan_def.py <Vulkan-Headers/include> <out.def>
"""
import re
import sys

SECTIONS = {
    'vulkan_core.h':  {'VK_VERSION_1_0', 'VK_VERSION_1_1', 'VK_KHR_surface', 'VK_KHR_swapchain'},
    'vulkan_win32.h': {'VK_KHR_win32_surface'},
}

SECTION_RE = re.compile(r'^#define (VK_[A-Za-z0-9_]+) 1\s*$')
PROTO_RE = re.compile(r'^VKAPI_ATTR\s.+\sVKAPI_CALL\s+(vk[A-Za-z0-9]+)\(')


def collect(path, wanted):
    names = []
    section = None
    with open(path, encoding='utf-8') as f:
        for line in f:
            m = SECTION_RE.match(line)
            if m:
                section = m.group(1)
                continue
            m = PROTO_RE.match(line)
            if m and section in wanted:
                names.append(m.group(1))
    return names


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    inc, out = sys.argv[1], sys.argv[2]
    names = []
    for header, wanted in SECTIONS.items():
        found = collect(f'{inc}/vulkan/{header}', wanted)
        if not found:
            print(f'vulkan_def: в {header} не нашлось ни одной функции')
            return 1
        names += found
    names = sorted(set(names))
    with open(out, 'w', encoding='utf-8') as f:
        f.write('LIBRARY vulkan-1.dll\nEXPORTS\n')
        for n in names:
            f.write(f'    {n}\n')
    print(f'vulkan_def: {len(names)} функций -> {out}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
