Обработка заняла 1m 14s

Для актуального main Galdhold путь под Windows уже предусмотрен самим проектом: Windows-сборка делается кросс-компиляцией на Linux через Clang + LLD + MinGW-w64, а затем получается самостоятельный Galdhold.exe с ассетами рядом. Репозиторий прямо указывает, что настоящая Windows-сборка пока ещё не проходила полноценный пользовательский прогон, поэтому первый запуск будет одновременно реальным тестом Windows-ветки. Последний main сейчас — e0dd1d0 от 5 октября 2026.

Для Windows здесь оптимально использовать WSL 2 + Ubuntu 24.04: именно Ubuntu 24.04 использует и описанный CI-набор проекта. Microsoft официально рекомендует установку WSL командой wsl --install. 

1. Установить WSL 2

Открой PowerShell от имени администратора:

wsl --install -d Ubuntu-24.04

После установки перезагрузи Windows.

Проверка:

wsl --status
wsl -l -v

У Ubuntu должна быть версия 2.

При первом запуске Ubuntu:

wsl -d Ubuntu-24.04

создай Linux-пользователя и пароль.

Можно также обновить WSL:

wsl --update

Microsoft указывает, что новые установки через wsl --install используют WSL 2 по умолчанию. 


---

2. Подготовить Ubuntu

Теперь все следующие команды — в окне Ubuntu/WSL, не в PowerShell.

sudo apt-get update

sudo apt-get install -y \
    git \
    clang \
    lld \
    llvm \
    g++-mingw-w64-x86-64-posix \
    cmake \
    ninja-build \
    glslang-tools \
    wine64 \
    python3 \
    zip \
    unzip

Проверить основные инструменты:

clang++ --version
ld.lld --version
llvm-dlltool --version
cmake --version
ninja --version
python3 --version
wine64 --version
x86_64-w64-mingw32-g++ --version

Набор соответствует тому, который использует Windows-сборка проекта: clang, lld, llvm, g++-mingw-w64-x86-64-posix, cmake, ninja, glslang-tools и wine64.


---

3. Клонировать Galdhold

Я рекомендую собирать репозиторий в Linux-файловой системе WSL, а не под /mnt/c: компиляция C++/CMake/SDL будет заметно приятнее по I/O.

Например:

mkdir -p ~/projects
cd ~/projects
git clone https://github.com/dpsmpx/Galdhold.git
cd Galdhold

Поскольку репозиторий закрытый, GitHub попросит пройти аутентификацию.

После клонирования:

git status
git branch --show-current
git log -1 --oneline

Ожидается:

main
e0dd1d0 ...

Зафиксировать именно актуальный main:

git switch main
git pull --ff-only origin main

И ещё раз:

git log -1 --oneline


---

4. Проверить, что рабочее дерево чистое

Перед сборкой:

git status --short

Нормальный результат — пустой вывод.

Также полезно:

git rev-parse --short HEAD
git branch --show-current


---

5. Скачать закреплённые зависимости

Сам проект уже содержит tools/deps.sh, который не берет зависимости «как получится», а скачивает конкретно закреплённые коммиты GLM, EnTT, toml++, Vulkan-Headers, SDL и zlib.

Поэтому вручную клонировать их не нужно.

Выполни:

./tools/deps.sh glm entt tomlplusplus Vulkan-Headers SDL zlib

После этого:

du -sh third_party


---

6. Собрать Windows-версию

Это основной шаг.

./tools/windows/build.sh

Скрипт сам:

1. проверит зависимости;
2. скачает недостающие pinned dependencies;
3. скомпилирует все GLSL-шейдеры;
4. скопирует игровой контент;
5. соберёт Windows-программу через CMake/Ninja;
6. сделает Galdhold.exe;
7. создаст отдельный файл символов отладки;
8. упакует всё в ZIP;
9. проверит состав ZIP.

При успешной сборке в конце будет примерно:

✓ собрано: .../build/windows/Galdhold/Galdhold.exe


---

7. Проверить результат

ls -lh build/windows/Galdhold/Galdhold.exe
ls -lh build/windows/Galdhold-windows.zip

И:

find build/windows/Galdhold -maxdepth 3 -type f | sort

Должны присутствовать как минимум:

Galdhold.exe
THIRD_PARTY_NOTICES.txt
assets/content/...
assets/shaders/...

Важно: Windows-сборка сделана так, чтобы C++/MinGW runtime и winpthreads были статически встроены. Отдельно игроку нужны системные компоненты Windows и vulkan-1.dll от драйвера видеокарты. Это соответствует текущему tools/windows/build.sh и tools/desktop/CMakeLists.txt.


---

8. Рекомендуемая дополнительная проверка под Wine

Перед первым настоящим запуском Windows можно прогнать встроенный системный тест:

./tools/windows/check.sh

Это не заменяет настоящий Windows-запуск: Wine проверяет файловую систему, Unicode-пути, сохранения, crash-reporting, отсутствие Vulkan DLL и структуру Windows-пакета.

При успешном выполнении увидишь серию:

ok ...

и отсутствие FAIL.

Текущий аудит проекта уже фиксировал успешную работу tools/windows/build.sh и tools/windows/check.sh под Wine. При этом сам проект честно отмечает, что окно, настоящий Vulkan-GPU, мышь, клавиатура, DPI, геймпад и т. п. ещё нужно проверить на реальной Windows.


---

9. Проверить Vulkan на самой Windows

Теперь перейди обратно в PowerShell.

where.exe vulkan-1.dll

Также можно посмотреть видеокарту:

Get-CimInstance Win32_VideoController |
    Select-Object Name, DriverVersion

Если vulkan-1.dll не находится, сначала обнови/установи драйвер видеокарты NVIDIA/AMD/Intel.

Требование текущего Galdhold для Windows — 64-битная Windows + GPU/драйвер с Vulkan 1.1.


---

10. Перенести игру из WSL в Windows

В Ubuntu выполни:

WIN_USERPROFILE="$(cmd.exe /C echo %USERPROFILE% | tr -d '\r')"
WIN_ROOT="$(wslpath -u "$WIN_USERPROFILE")"

mkdir -p "$WIN_ROOT/Desktop/Galdhold"

cp -r build/windows/Galdhold/. \
      "$WIN_ROOT/Desktop/Galdhold/"

Проверить:

ls -lh "$WIN_ROOT/Desktop/Galdhold/Galdhold.exe"

Получится обычная Windows-папка:

Desktop\
└── Galdhold\
    ├── Galdhold.exe
    ├── THIRD_PARTY_NOTICES.txt
    └── assets\
        ├── content\
        └── shaders\

Не запускай .exe, отделив его от assets: текущая сборка ожидает игровые данные рядом с программой.


---

11. Первый запуск

Самый удобный вариант — открыть папку в Windows Explorer:

explorer.exe "$WIN_ROOT/Desktop/Galdhold"

После этого в Explorer дважды нажми:

Galdhold.exe

Или непосредственно из PowerShell:

& "$env:USERPROFILE\Desktop\Galdhold\Galdhold.exe"


---

12. Можно запускать и прямо из WSL

WSL умеет запускать Windows .exe.

Например:

"$WIN_ROOT/Desktop/Galdhold/Galdhold.exe"

Но для первой проверки я бы запускал именно из обычной Windows-среды, чтобы поведение максимально соответствовало будущему Steam-запуску.


---

13. Где будут сохранения

Для Windows проект использует %APPDATA%, а не каталог программы.

Проверить в PowerShell:

explorer.exe "$env:APPDATA"

И искать каталог игры.

В текущей документации проекта указан путь данных вида:

%APPDATA%\VoxelRPG

При этом имя проекта уже переименовано в Galdhold, поэтому после первого запуска лучше ориентироваться на фактически созданный каталог, а не переносить его вручную.


---

14. Первый игровой тест

Поскольку это фактически первая проверка Galdhold на настоящей Windows, я бы после запуска не просто посмотрел главное меню, а последовательно проверил:

1. Запуск
2. Главное меню
3. Создание нового мира
4. Генерация стартовой области
5. Первый кадр мира
6. Движение WASD
7. Поворот мышью
8. Прыжок
9. Атака
10. Взаимодействие
11. Инвентарь
12. Смена предметов
13. Пауза через Esc
14. Выход из паузы
15. Alt+Tab
16. F11 / полноэкранный режим
17. Возврат из полноэкранного режима
18. Сохранение
19. Выход из игры
20. Повторный запуск
21. Загрузка сохранённого мира


---

15. Управление

В текущей desktop-реализации:

W A S D  — движение
мышь     — взгляд
Space    — прыжок
F        — атака
E        — взаимодействие
Q        — предмет
Z        — ломать блок
C        — ставить блок
Shift    — бег
Ctrl     — рывок
R        — защита
P        — пауза
Esc      — назад / пауза

Дополнительно предусмотрен геймпад.


---

16. Полезный вариант: отдельная папка для тестовых сборок

Я бы организовал Windows-часть так:

Desktop\
└── Galdhold\
    ├── current\
    ├── test-2026-10-06\
    └── ...

Тогда после следующей сборки можно не уничтожать предыдущую:

mkdir -p "$WIN_ROOT/Desktop/Galdhold/test-2026-10-06"

cp -r build/windows/Galdhold/. \
      "$WIN_ROOT/Desktop/Galdhold/test-2026-10-06/"

Запуск:

& "$env:USERPROFILE\Desktop\Galdhold\test-2026-10-06\Galdhold.exe"


---

17. Если хочешь сохранить именно текущий билд main

После сборки сохрани SHA:

git rev-parse HEAD > build/windows/Galdhold-build-commit.txt
cat build/windows/Galdhold-build-commit.txt

Например:

e0dd1d07c6f09962b2e536b5f605a60adc61f0b9

Так потом будет однозначно понятно, на какой версии игры произошёл баг.


---

18. Полный сценарий от нуля до запуска

Если WSL уже установлен, практически весь процесс сводится к этому блоку:

PowerShell — один раз

wsl --install -d Ubuntu-24.04
wsl --update
wsl -l -v

После перезагрузки открыть Ubuntu.

Ubuntu/WSL

sudo apt-get update

sudo apt-get install -y \
    git \
    clang \
    lld \
    llvm \
    g++-mingw-w64-x86-64-posix \
    cmake \
    ninja-build \
    glslang-tools \
    wine64 \
    python3 \
    zip \
    unzip

mkdir -p ~/projects
cd ~/projects

git clone https://github.com/dpsmpx/Galdhold.git
cd Galdhold

git switch main
git pull --ff-only origin main

./tools/windows/build.sh

./tools/windows/check.sh

WIN_USERPROFILE="$(cmd.exe /C echo %USERPROFILE% | tr -d '\r')"
WIN_ROOT="$(wslpath -u "$WIN_USERPROFILE")"

mkdir -p "$WIN_ROOT/Desktop/Galdhold"

cp -r build/windows/Galdhold/. \
      "$WIN_ROOT/Desktop/Galdhold/"

explorer.exe "$WIN_ROOT/Desktop/Galdhold"

После этого в Windows:

& "$env:USERPROFILE\Desktop\Galdhold\Galdhold.exe"


---

Важный момент именно для Galdhold

Текущая архитектура проекта специально сделана так, что Windows не требует отдельной Windows-версии игрового кода: используется тот же C++-код игры и движка, а desktop-платформа реализована через SDL3; Windows затем собирается из этого desktop-target через MinGW-w64. Windows-пакет содержит одну программу и игровые ассеты, а Vulkan загружается через системный vulkan-1.dll.

Поэтому самый правильный путь сейчас:

Windows → WSL 2 → Ubuntu 24.04 → tools/windows/build.sh → настоящий Galdhold.exe → запуск уже на Windows GPU.

И это как раз даст тебе первую реальную проверку той части проекта, которая до сих пор оставалась непроверенной на физической Windows.

[Открыть репозиторий Galdhold](https://github.com/dpsmpx/Galdhold?utm_source=chatgpt.com)
