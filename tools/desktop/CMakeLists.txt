# ============================================================
# Galdhold на компьютере (SDL3): Linux — рабочий инструмент
# (решение Р2 в docs/direction/DECISIONS.md), собирается скриптом
# tools/desktop/run.sh; Windows — продукт к выпуску (Р2, К5),
# кросс-сборкой на Linux: tools/windows/build.sh с
# tools/windows/toolchain.cmake.
#
# Исходники — те же, что у APK, кроме платформы Android: игра и
# движок одни, отличается только platform/.
# ============================================================
cmake_minimum_required(VERSION 3.22)
project(galdhold_desktop LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Выпуск — с флагами APK (app/src/main/cpp/CMakeLists.txt): -O2 и
# -ffast-math без -ffinite-math-only, иначе проверки на NaN и
# бесконечность выбрасываются. Символы — всегда: по ним читается
# отчёт о падении. Формат — DWARF и на Windows: CodeView (PDB) при
# эмулируемых локальных для потока переменных (ниже) ссылается на
# символы, которых нет, и не линкуется; tools/windows/build.sh уносит
# символы в отдельный файл. -ffp-contract=off — тоже как у APK: без
# слияния FMA мир по одному зерну тот же, что на телефоне (DECISIONS Р2).
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -g -ffast-math -fno-finite-math-only -ffp-contract=off")

get_filename_component(PROJ "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(SRC "${PROJ}/app/src/main/cpp/src")
set(TP  "${PROJ}/third_party")

# Пути исходников в программе и символах — от корня репозитория, а не
# абсолютные: __FILE__ ассертов и разборщика TOML уносил в программу
# игрока путь машины сборки (с именем пользователя), а один коммит на
# двух машинах давал разные байты. tools/symbolize.sh печатает строки
# от корня репозитория.
add_compile_options("-ffile-prefix-map=${PROJ}/=")
# Каталог компиляции в символах — «.»: иначе карта путей делает его
# build/windows/cmake, и разбор адресов клеит его к пути исходника
# (несуществующий build/windows/cmake/app/…). Флаг есть только у clang
# (им собираются Windows и hostcheck); с GCC строки — с каталогом сборки.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options("-fdebug-compilation-dir=.")
    # Один мир на всех платформах (DECISIONS Р2): без слияния FMA при
    # любом типе сборки (tools/desktop/run.sh — RelWithDebInfo), и без
    # crtfastmath. Компоновка с -ffast-math подключает его к программе,
    # и он включает сброс денормалов в ноль (FTZ/DAZ) — у телефона его
    # нет: библиотеку Android clang компонует без crtfastmath. Денормал,
    # сброшенный в ноль, менял бы последний бит мира.
    add_compile_options("-ffp-contract=off")
    # Строка компоновки идёт после флагов выпуска с -ffast-math, и
    # последний флаг побеждает: crtfastmath не подключается.
    add_link_options("-fno-fast-math")
endif()

# Без SDL3 собирается игра только для прогона без окна
# (galdhold --headless N): так её кадры проверяет hostcheck на lavapipe,
# не собирая SDL.
option(VOXEL_DESKTOP_SDL "Окно SDL3; OFF — только режим без окна" ON)

# ---- SDL3: из исходников, статически ----
if(VOXEL_DESKTOP_SDL)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON  CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    add_subdirectory("${TP}/SDL" "${CMAKE_BINARY_DIR}/SDL" EXCLUDE_FROM_ALL)
endif()

# ---- Vulkan и zlib ----
if(WIN32)
    # vulkan-1.dll ставит драйвер видеокарты. Библиотеки импорта к нему
    # у MinGW нет: её делает llvm-dlltool из списка функций ядра 1.0–1.1
    # и окна (tools/windows/vulkan_def.py) — функция за его пределами не
    # слинкуется, и это видно при сборке, а не у игрока. Импорт —
    # отложенный (ниже, --delayload): без драйвера программа всё равно
    # запускается и говорит игроку, что нужна видеокарта с Vulkan
    # (SdlPlatform::init), вместо системного окна «не найден
    # vulkan-1.dll» до первой строки игры. Отложенный импорт lld строит
    # только из короткой библиотеки llvm-dlltool; у dlltool GNU таблица
    # адресов попадает в память только для чтения, и первый же вызов
    # падает.
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(VK_DEF     "${CMAKE_BINARY_DIR}/vulkan-1.def")
    set(VULKAN_LIB "${CMAKE_BINARY_DIR}/libvulkan-1.a")
    add_custom_command(OUTPUT "${VULKAN_LIB}"
        COMMAND "${Python3_EXECUTABLE}" "${PROJ}/tools/windows/vulkan_def.py"
                "${TP}/Vulkan-Headers/include" "${VK_DEF}"
        COMMAND "${VOXEL_DLLTOOL}" -m i386:x86-64 -d "${VK_DEF}" -l "${VULKAN_LIB}"
        DEPENDS "${PROJ}/tools/windows/vulkan_def.py"
        COMMENT "библиотека импорта vulkan-1.dll")
    add_custom_target(vulkan_implib DEPENDS "${VULKAN_LIB}")

    # zlib — исходниками (third_party/zlib, коммит — в
    # tools/windows/build.sh): системной в Windows нет.
    set(ZLIB_SOURCES adler32 compress crc32 deflate inffast inflate inftrees trees uncompr zutil)
    list(TRANSFORM ZLIB_SOURCES PREPEND "${TP}/zlib/")
    list(TRANSFORM ZLIB_SOURCES APPEND ".c")
    add_library(zlib_static STATIC ${ZLIB_SOURCES})
    target_include_directories(zlib_static SYSTEM PUBLIC "${TP}/zlib")
    set(ZLIB_LIB zlib_static)
    # Потоки C++ MinGW-w64 стоят на winpthreads; winmm — шаг таймера
    # для предела кадров на старой Windows (core/frame_pacer.cpp).
    set(SYSTEM_LIBS pthread winmm)
else()
    find_library(VULKAN_LIB NAMES vulkan libvulkan.so.1 REQUIRED)
    set(ZLIB_LIB z)
    set(SYSTEM_LIBS pthread dl)
endif()

# ---- Движок: своя цель (решение Р1) ----
# Список исходников — общий с APK (app/src/main/cpp/cmake/
# engine_sources.cmake); платформа здесь — SDL3, а не Android.
set(CPP "${PROJ}/app/src/main/cpp")
include("${CPP}/cmake/engine_sources.cmake")
if(VOXEL_DESKTOP_SDL)
    set(ENGINE_SOURCES ${VOXEL_ENGINE_SOURCES} ${VOXEL_ENGINE_SDL_SOURCES})
else()
    set(ENGINE_SOURCES ${VOXEL_ENGINE_SOURCES})
endif()
list(TRANSFORM ENGINE_SOURCES PREPEND "${CPP}/")

set(WARNINGS -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)

# Объектная, как в APK: в программу входят все объекты движка.
add_library(voxel_engine OBJECT ${ENGINE_SOURCES})
target_include_directories(voxel_engine PUBLIC "${SRC}")
target_include_directories(voxel_engine SYSTEM PUBLIC
    "${TP}/glm" "${TP}/entt/include" "${TP}/Vulkan-Headers/include")
target_include_directories(voxel_engine SYSTEM PRIVATE "${TP}/tomlplusplus/include")
target_compile_definitions(voxel_engine PUBLIC
    GLM_FORCE_DEPTH_ZERO_TO_ONE GLM_ENABLE_EXPERIMENTAL ENTT_NO_ETO)
# Как на устройстве: без исключений и RTTI.
target_compile_options(voxel_engine PUBLIC -fno-exceptions -fno-rtti)
if(WIN32)
    # libstdc++ MinGW-w64 собрана GCC, а у него локальные для потока
    # переменные — эмулируемые (__emutls_v.*); clang по умолчанию — нет,
    # и std::call_once не линкуется. Тот же способ, что у библиотеки.
    target_compile_options(voxel_engine PUBLIC -femulated-tls)
endif()
target_compile_options(voxel_engine PRIVATE ${WARNINGS})
target_link_libraries(voxel_engine PUBLIC "${VULKAN_LIB}" ${ZLIB_LIB} ${SYSTEM_LIBS})
if(WIN32)
    add_dependencies(voxel_engine vulkan_implib)
    target_link_options(voxel_engine PUBLIC -Wl,--delayload=vulkan-1.dll)
endif()
if(VOXEL_DESKTOP_SDL)
    target_link_libraries(voxel_engine PUBLIC SDL3::SDL3-static)
else()
    # Сборка без окна — только для проверок (hostcheck): в ней и крюки
    # проверок (VOXEL_TEST_HOOKS, --lose-device-at). Игроку она не
    # уходит, и в выпуске таких входов нет (план защиты, шаг 2.6).
    target_compile_definitions(voxel_engine PUBLIC VOXEL_NO_SDL VOXEL_TEST_HOOKS)
endif()

# ---- Игра: всё остальное, кроме платформ ----
file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS "${SRC}/*.cpp")
set(NOT_GAME ${VOXEL_ENGINE_SOURCES} ${VOXEL_ENGINE_ANDROID_SOURCES} ${VOXEL_ENGINE_SDL_SOURCES})
list(TRANSFORM NOT_GAME PREPEND "${CPP}/")
list(REMOVE_ITEM GAME_SOURCES ${NOT_GAME})

add_executable(galdhold ${GAME_SOURCES})
target_link_libraries(galdhold PRIVATE voxel_engine)
target_compile_options(galdhold PRIVATE ${WARNINGS})

# ---- Отпечаток сборки: тот же скрипт, что у APK и полигона ----
#
# Коммит — в журнале запуска и в каждом отчёте о падении (crash::init):
# адреса отчёта игрока читаются только символами той же сборки
# (docs/audits/WINDOWS_PRODUCT_AUDIT.md, Н3). Считается на каждую
# сборку, а не при настройке CMake (cmake/build_sha.cmake).
set(DESKTOP_SHA_DIR "${CMAKE_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${DESKTOP_SHA_DIR}")
set(DESKTOP_SHA_ARGS -DOUT=${DESKTOP_SHA_DIR}/build_sha.h -DSRC=${PROJ})
set(DESKTOP_SHA_OUT "${DESKTOP_SHA_DIR}/build_sha.h")
if(WIN32)
    list(APPEND DESKTOP_SHA_ARGS -DRC_IN=${PROJ}/tools/windows/version.rc.in
                                 -DRC_OUT=${DESKTOP_SHA_DIR}/version.rc)
    list(APPEND DESKTOP_SHA_OUT "${DESKTOP_SHA_DIR}/version.rc")
endif()
add_custom_target(galdhold_build_sha ALL
    COMMAND ${CMAKE_COMMAND} ${DESKTOP_SHA_ARGS}
            -P "${CPP}/cmake/build_sha.cmake"
    BYPRODUCTS ${DESKTOP_SHA_OUT}
    COMMENT "отпечаток сборки")
target_include_directories(galdhold PRIVATE "${DESKTOP_SHA_DIR}")
add_dependencies(galdhold galdhold_build_sha)

if(WIN32)
    # Одна программа без сопутствующих DLL: C++, libgcc и потоки —
    # статически. Окно без консоли; консоль для отладки —
    # -DVOXEL_WINDOWS_CONSOLE=ON (туда идёт поток ошибок журнала).
    option(VOXEL_WINDOWS_CONSOLE "Консольное окно рядом с игрой" OFF)
    target_link_options(galdhold PRIVATE -static)
    # Без метки времени в заголовке PE: один коммит — одни байты
    # программы (воспроизводимая сборка, отпечатки сборок для защиты).
    target_link_options(galdhold PRIVATE -Wl,--no-insert-timestamp)

    # Сведения о версии (VERSIONINFO) — текстом: у программы
    # без ресурса версии эвристики антивирусов строже (Н16). Версия —
    # ГГГГ.ММ.ДД.N по коммиту, одна на APK и Windows (CLAUDE.md, «Версия
    # игры»): её, как и отпечаток, пишет на каждую сборку цель
    # galdhold_build_sha выше — при настройке она застревала бы.
    enable_language(RC)
    set(VOXEL_VERSION_RC "${CMAKE_BINARY_DIR}/generated/version.rc")
    set_source_files_properties("${VOXEL_VERSION_RC}" PROPERTIES GENERATED TRUE)
    target_sources(galdhold PRIVATE "${VOXEL_VERSION_RC}")
    # Значок файла программы (решение автора 25 октября 2026): .ico из
    # вектора монограммы рисует tools/windows/build.sh (make_icon) и
    # передаёт сюда ресурс со ссылкой на него.
    set(VOXEL_WINDOWS_ICON_RC "" CACHE FILEPATH "Ресурс значка программы (icon.rc)")
    if(VOXEL_WINDOWS_ICON_RC)
        target_sources(galdhold PRIVATE "${VOXEL_WINDOWS_ICON_RC}")
    endif()
    if(NOT VOXEL_WINDOWS_CONSOLE)
        target_link_options(galdhold PRIVATE -mwindows)
    endif()
endif()
