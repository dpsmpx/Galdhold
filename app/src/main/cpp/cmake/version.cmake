# ============================================================
#  Версия игры: ГГГГ.ММ.ДД.N — дата и номер сборки за день
# ============================================================
#
# Правило — CLAUDE.md, «Версия игры» (поручение автора 8 октября 2026),
# подробности — docs/PROCESS.md, «Версия игры». День — дата коммита
# сборки (HEAD) по UTC; N — сколько коммитов истории HEAD сделано в
# этот день, включая сам HEAD. Сборка с одного коммита всегда даёт одну
# версию: номер не хранится и не коммитится, сборка воспроизводима.
# Неполная история git (клон с --depth) годится, если все коммиты дня
# в ней есть; нет — отказ с «git fetch --unshallow».
#
# Те же команды git — у APK (app/build.gradle, versionName и
# versionCode); что они не разошлись, сверяет
# tools/hostcheck/check_version.py.
#
# galdhold_version(<каталог в git> <имя> <код> <через запятые> [SOFT]):
#   <имя>            2026.10.08.3
#   <код>            2026100803 — versionCode Android: растёт с каждой сборкой
#   <через запятые>  2026,10,8,3 — FILEVERSION ресурса Windows (без
#                    ведущих нулей: 08 rc читает восьмеричным)
#   SOFT             версия не посчиталась — пустые значения и
#                    предупреждение вместо ошибки: так отпечаток сборки
#                    (build_sha.cmake) не валит сборку для проверок без
#                    git. Выпускаемое — APK и ресурс Windows — без версии
#                    не собирается.
#
# Скриптом — `cmake -DSRC=<каталог> -P version.cmake` — печатает имя и
# код через пробел.

function(galdhold_version src name_var code_var commas_var)
    set(${name_var} "" PARENT_SCOPE)
    set(${code_var} "" PARENT_SCOPE)
    set(${commas_var} "" PARENT_SCOPE)
    if("${ARGN}" STREQUAL "SOFT")
        set(level WARNING)
    else()
        set(level FATAL_ERROR)
    endif()
    execute_process(
        COMMAND git rev-parse --is-shallow-repository
        WORKING_DIRECTORY ${src}
        OUTPUT_VARIABLE shallow
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE rc
        ERROR_QUIET)
    if(NOT rc EQUAL 0)
        message(${level} "версия: нет git в ${src} — версия считается по истории коммитов")
        return()
    endif()
    execute_process(
        COMMAND ${CMAKE_COMMAND} -E env TZ=UTC0
                git log -1 --format=%cd --date=format-local:%Y-%m-%d HEAD
        WORKING_DIRECTORY ${src}
        OUTPUT_VARIABLE day
        OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT day MATCHES "^([0-9][0-9][0-9][0-9])-([0-9][0-9])-([0-9][0-9])$")
        message(${level} "версия: дата коммита не прочиталась: '${day}'")
        return()
    endif()
    set(y ${CMAKE_MATCH_1})
    set(m ${CMAKE_MATCH_2})
    set(d ${CMAKE_MATCH_3})
    # Неполная история (git clone --depth): у коммитов на её границе нет
    # родителей. Счёт ниже идёт по всей истории HEAD и останавливается на
    # первом коммите старше полуночи UTC, так что номер точен, если среди
    # коммитов дня граничного нет. Есть — коммитов дня может не хватать:
    # номер вышел бы меньше настоящего и повторил бы прежнюю сборку.
    # Коммит дня без родителей в неполной истории — граница (или корень
    # репозитория, начатого в тот же день: тоже отказ, осторожности ради).
    if(shallow STREQUAL "true")
        execute_process(
            COMMAND git rev-list --count --max-parents=0 "--since=${day} 00:00:00 +0000" HEAD
            WORKING_DIRECTORY ${src}
            OUTPUT_VARIABLE cut
            OUTPUT_STRIP_TRAILING_WHITESPACE
            RESULT_VARIABLE rc
            ERROR_QUIET)
        if(NOT rc EQUAL 0 OR NOT cut STREQUAL "0")
            message(${level} "версия: история git неполная — git fetch --unshallow")
            return()
        endif()
    endif()
    execute_process(
        COMMAND git rev-list --count "--since=${day} 00:00:00 +0000" HEAD
        WORKING_DIRECTORY ${src}
        OUTPUT_VARIABLE n
        OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT n MATCHES "^[0-9]+$" OR n LESS 1)
        message(${level} "версия: номер сборки за день не посчитался: '${n}'")
        return()
    endif()
    if(n GREATER 99)
        message(${level} "версия: ${n} сборок за ${day} — versionCode вмещает 99 за день")
        return()
    endif()
    math(EXPR code "${y}${m}${d} * 100 + ${n}")
    math(EXPR mm "${m} + 0")
    math(EXPR dd "${d} + 0")
    set(${name_var} "${y}.${m}.${d}.${n}" PARENT_SCOPE)
    set(${code_var} "${code}" PARENT_SCOPE)
    set(${commas_var} "${y},${mm},${dd},${n}" PARENT_SCOPE)
endfunction()

if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
    if(NOT SRC)
        set(SRC ${CMAKE_CURRENT_LIST_DIR})
    endif()
    galdhold_version(${SRC} name code commas)
    execute_process(COMMAND ${CMAKE_COMMAND} -E echo "${name} ${code}")
endif()
