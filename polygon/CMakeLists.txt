# ============================================================
# Полигон движка (решение Р5, docs/direction/DECISIONS.md): программа,
# собранная ТОЛЬКО из движка и своих исходников. Игровых файлов в
# сборке нет — если движку понадобится символ Galdhold, полигон не
# слинкуется. Собирается скриптом polygon/run.sh; hostcheck собирает
# его без SDL и гоняет автоматический режим на lavapipe.
#
# Эту же CMake берёт сборка APK полигона (polygon/android/build.gradle):
# на Android полигон — библиотека libpolygon.so для NativeActivity на
# платформе Android движка.
# ============================================================
cmake_minimum_required(VERSION 3.22)
project(engine_polygon LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

get_filename_component(PROJ "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(SRC "${PROJ}/app/src/main/cpp/src")
set(TP  "${PROJ}/third_party")

# ---- Движок: тот же список, что у APK и Galdhold на компьютере ----
set(CPP "${PROJ}/app/src/main/cpp")
include("${CPP}/cmake/engine_sources.cmake")

set(WARNINGS -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)

# ---- Полигон: только свои исходники ----
file(GLOB POLYGON_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")

# ---- Отпечаток сборки в журнале: тот же скрипт, что у игры ----
#
# Без него таблицу замера с телефона не привязать к коду. Считается на
# каждую сборку, а не при настройке CMake (подробности — в
# cmake/build_sha.cmake).
set(POLY_SHA_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${POLY_SHA_DIR}")
add_custom_target(polygon_build_sha ALL
    COMMAND ${CMAKE_COMMAND}
            -DOUT=${POLY_SHA_DIR}/build_sha.h
            -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
            -P "${CPP}/cmake/build_sha.cmake"
    BYPRODUCTS "${POLY_SHA_DIR}/build_sha.h"
    COMMENT "отпечаток сборки полигона")

if(ANDROID)
    # ============================================================
    # APK полигона
    # ============================================================
    #
    # Полигон на телефоне меряет, поэтому собирается с оптимизацией и
    # в отладочном APK: иначе замер показал бы -O0. Флаги — те же, что
    # у release игры (app/src/main/cpp/CMakeLists.txt), без LTO: сборка
    # короче, а меряется в основном GPU.
    set(OPT "-O2 -ffast-math -fno-finite-math-only -fno-exceptions -fno-rtti")
    set(CMAKE_CXX_FLAGS_DEBUG   "${OPT} -g")
    set(CMAKE_CXX_FLAGS_RELEASE "${OPT}")

    set(GLUE_DIR "${ANDROID_NDK}/sources/android/native_app_glue")
    if(NOT EXISTS "${GLUE_DIR}/android_native_app_glue.c")
        message(FATAL_ERROR "native_app_glue не найден в NDK: ${GLUE_DIR}")
    endif()
    add_library(native_app_glue STATIC "${GLUE_DIR}/android_native_app_glue.c")
    target_include_directories(native_app_glue PUBLIC "${GLUE_DIR}")

    set(ENGINE_SOURCES ${VOXEL_ENGINE_SOURCES} ${VOXEL_ENGINE_ANDROID_SOURCES})
    list(TRANSFORM ENGINE_SOURCES PREPEND "${CPP}/")
    add_library(voxel_engine OBJECT ${ENGINE_SOURCES})
    target_include_directories(voxel_engine PUBLIC "${SRC}")
    target_include_directories(voxel_engine SYSTEM PUBLIC "${TP}/glm" "${TP}/entt/include")
    target_include_directories(voxel_engine SYSTEM PRIVATE "${TP}/tomlplusplus/include")
    target_compile_definitions(voxel_engine PUBLIC
        GLM_FORCE_DEPTH_ZERO_TO_ONE GLM_FORCE_RADIANS GLM_ENABLE_EXPERIMENTAL
        VK_USE_PLATFORM_ANDROID_KHR ENTT_NO_ETO)
    target_compile_options(voxel_engine PRIVATE ${WARNINGS} -fvisibility=hidden)
    # libaaudio не линкуется: движок берёт её через dlopen (она с API
    # 26, а минимум — 24), как в APK игры.
    target_link_libraries(voxel_engine PUBLIC native_app_glue android log vulkan z)

    # Замеры и сессия с хоста — не для телефона: у них своя командная
    # строка (main.cpp), а на Android её нет.
    list(FILTER POLYGON_SOURCES EXCLUDE REGEX "/(main|gpubench|bench|soak)\\.cpp$")
    add_library(polygon SHARED ${POLYGON_SOURCES})
    target_link_libraries(polygon PRIVATE voxel_engine)
    target_include_directories(polygon PRIVATE "${POLY_SHA_DIR}")
    add_dependencies(polygon polygon_build_sha)
    target_compile_options(polygon PRIVATE ${WARNINGS} -fvisibility=hidden)
    # Точку входа NativeActivity система ищет через dlsym, и без -u
    # линковщик не вытянет glue из статической библиотеки: APK
    # установится и упадёт при запуске без единой строки журнала.
    target_link_options(polygon PRIVATE -u ANativeActivity_onCreate)
    # Страницы памяти 16 КБ (Google Play — для targetSdk 35 и выше):
    # сегменты LOAD выровнены на 16384. NDK r28+ делает это сам; флаги
    # здесь — чтобы смена NDK на старый не вернула 4 КБ молча.
    # Проверка — tools/hostcheck/check_android_api.py.
    target_link_options(polygon PRIVATE "-Wl,-z,max-page-size=16384" "-Wl,-z,common-page-size=16384")
    return()
endif()

# ============================================================
# Компьютер: окно SDL3 или без окна
# ============================================================

# Точка входа APK — только на Android.
list(FILTER POLYGON_SOURCES EXCLUDE REGEX "/android_main\\.cpp$")

# Без SDL3 — только автоматический режим (polygon --auto) и замеры.
option(POLYGON_SDL "Окно SDL3; OFF — только автоматический режим" ON)

if(POLYGON_SDL)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON  CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    add_subdirectory("${TP}/SDL" "${CMAKE_BINARY_DIR}/SDL" EXCLUDE_FROM_ALL)
endif()

find_library(VULKAN_LIB NAMES vulkan libvulkan.so.1 REQUIRED)

if(POLYGON_SDL)
    set(ENGINE_SOURCES ${VOXEL_ENGINE_SOURCES} ${VOXEL_ENGINE_SDL_SOURCES})
else()
    set(ENGINE_SOURCES ${VOXEL_ENGINE_SOURCES})
endif()
list(TRANSFORM ENGINE_SOURCES PREPEND "${CPP}/")

add_library(voxel_engine OBJECT ${ENGINE_SOURCES})
target_include_directories(voxel_engine PUBLIC "${SRC}")
target_include_directories(voxel_engine SYSTEM PUBLIC
    "${TP}/glm" "${TP}/entt/include" "${TP}/Vulkan-Headers/include")
target_include_directories(voxel_engine SYSTEM PRIVATE "${TP}/tomlplusplus/include")
target_compile_definitions(voxel_engine PUBLIC
    GLM_FORCE_DEPTH_ZERO_TO_ONE GLM_ENABLE_EXPERIMENTAL ENTT_NO_ETO)
target_compile_options(voxel_engine PUBLIC -fno-exceptions -fno-rtti)
target_compile_options(voxel_engine PRIVATE ${WARNINGS})
target_link_libraries(voxel_engine PUBLIC "${VULKAN_LIB}" z pthread dl)
if(POLYGON_SDL)
    target_link_libraries(voxel_engine PUBLIC SDL3::SDL3-static)
else()
    target_compile_definitions(voxel_engine PUBLIC VOXEL_NO_SDL)
endif()

add_executable(polygon ${POLYGON_SOURCES})
target_link_libraries(polygon PRIVATE voxel_engine)
target_include_directories(polygon PRIVATE "${POLY_SHA_DIR}")
add_dependencies(polygon polygon_build_sha)
target_compile_options(polygon PRIVATE ${WARNINGS})
