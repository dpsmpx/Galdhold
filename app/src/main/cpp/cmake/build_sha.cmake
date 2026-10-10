# ============================================================
#  Отпечаток сборки — считается НА КАЖДУЮ сборку, не при настройке
# ============================================================
#
# Раньше `git rev-parse` стоял прямо в CMakeLists и выполнялся на этапе
# конфигурации. CMake настраивается один раз и переиспользуется, так что
# метка застревала: журнал с устройства показывал давнишний коммит, и по
# нему нельзя было понять, какая сборка на самом деле запущена. Ровно
# так и вышло — сборку со старым шейдером журнал подписал чужим SHA.
#
# Метка помечается «грязной», если рабочее дерево отличается от коммита:
# APK, собранный поверх незакоммиченных правок, — это не тот коммит, и
# подписывать его чистым SHA значит врать.
#
# Файл переписывается только при изменении: иначе каждая сборка
# пересобирала бы всё, что его включает.

execute_process(
    COMMAND git rev-parse --short HEAD
    WORKING_DIRECTORY ${SRC}
    OUTPUT_VARIABLE SHA
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)

if(NOT SHA)
    set(SHA "без git")
else()
    execute_process(
        COMMAND git status --porcelain
        WORKING_DIRECTORY ${SRC}
        OUTPUT_VARIABLE DIRT
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
    if(DIRT)
        set(SHA "${SHA}-грязный")
    endif()
endif()

# Версия игры (cmake/version.cmake) — тем же проходом: она тоже от
# коммита и застревала бы при настройке так же, как метка. Без git —
# «без версии», как и «без git» у метки: сборка для проверок не падает.
include(${CMAKE_CURRENT_LIST_DIR}/version.cmake)
galdhold_version(${SRC} VERSION VERSION_CODE VERSION_COMMAS SOFT)
if(NOT VERSION)
    set(VERSION "без версии")
endif()

set(TEXT "#pragma once\n#define VOXEL_BUILD_SHA \"${SHA}\"\n#define VOXEL_BUILD_VERSION \"${VERSION}\"\n")

set(OLD "")
if(EXISTS ${OUT})
    file(READ ${OUT} OLD)
endif()
if(NOT OLD STREQUAL TEXT)
    file(WRITE ${OUT} "${TEXT}")
endif()

# Ресурс версии программы Windows (tools/windows/version.rc.in) — тоже
# на каждую сборку: версия меняется с каждым коммитом. Без версии
# программа для игроков не собирается.
if(RC_IN AND RC_OUT)
    if(NOT VERSION_CODE)
        message(FATAL_ERROR "версия программы Windows не посчиталась — см. предупреждение выше")
    endif()
    set(VOXEL_VERSION ${VERSION})
    set(VOXEL_VERSION_COMMAS ${VERSION_COMMAS})
    configure_file(${RC_IN} ${RC_OUT}.new @ONLY)
    file(READ ${RC_OUT}.new RC_TEXT)
    set(RC_OLD "")
    if(EXISTS ${RC_OUT})
        file(READ ${RC_OUT} RC_OLD)
    endif()
    if(NOT RC_OLD STREQUAL RC_TEXT)
        file(WRITE ${RC_OUT} "${RC_TEXT}")
    endif()
    file(REMOVE ${RC_OUT}.new)
endif()
