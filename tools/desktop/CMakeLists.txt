# ============================================================
# VoxelRPG на компьютере (SDL3, Linux) — рабочий инструмент
# (решение Р2 в docs/direction/DECISIONS.md): настоящая игра без
# телефона. Собирается скриптом tools/desktop/run.sh.
#
# Исходники — те же, что у APK, кроме платформы Android: игра и
# движок одни, отличается только platform/.
# ============================================================
cmake_minimum_required(VERSION 3.22)
project(voxelrpg_desktop LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

get_filename_component(PROJ "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(SRC "${PROJ}/app/src/main/cpp/src")
set(TP  "${PROJ}/third_party")

# Без SDL3 собирается игра только для прогона без окна
# (voxelrpg --headless N): так её кадры проверяет hostcheck на lavapipe,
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

# ---- Vulkan: загрузчик системы ----
find_library(VULKAN_LIB NAMES vulkan libvulkan.so.1 REQUIRED)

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
target_compile_options(voxel_engine PRIVATE ${WARNINGS})
target_link_libraries(voxel_engine PUBLIC "${VULKAN_LIB}" z pthread dl)
if(VOXEL_DESKTOP_SDL)
    target_link_libraries(voxel_engine PUBLIC SDL3::SDL3-static)
else()
    target_compile_definitions(voxel_engine PUBLIC VOXEL_NO_SDL)
endif()

# ---- Игра: всё остальное, кроме платформ ----
file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS "${SRC}/*.cpp")
set(NOT_GAME ${VOXEL_ENGINE_SOURCES} ${VOXEL_ENGINE_ANDROID_SOURCES} ${VOXEL_ENGINE_SDL_SOURCES})
list(TRANSFORM NOT_GAME PREPEND "${CPP}/")
list(REMOVE_ITEM GAME_SOURCES ${NOT_GAME})

add_executable(voxelrpg ${GAME_SOURCES})
target_link_libraries(voxelrpg PRIVATE voxel_engine)
target_compile_options(voxelrpg PRIVATE ${WARNINGS})
