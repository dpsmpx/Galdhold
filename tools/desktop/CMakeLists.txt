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

# ---- SDL3: из исходников, статически ----
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON  CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
add_subdirectory("${TP}/SDL" "${CMAKE_BINARY_DIR}/SDL" EXCLUDE_FROM_ALL)

# ---- Vulkan: загрузчик системы ----
find_library(VULKAN_LIB NAMES vulkan libvulkan.so.1 REQUIRED)

# ---- Игра и движок ----
file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS "${SRC}/*.cpp")
list(FILTER GAME_SOURCES EXCLUDE REGEX "/platform/android/")

add_executable(voxelrpg ${GAME_SOURCES})
target_include_directories(voxelrpg PRIVATE "${SRC}")
target_include_directories(voxelrpg SYSTEM PRIVATE
    "${TP}/glm" "${TP}/entt/include" "${TP}/Vulkan-Headers/include"
    "${TP}/tomlplusplus/include")
target_compile_definitions(voxelrpg PRIVATE
    GLM_FORCE_DEPTH_ZERO_TO_ONE GLM_ENABLE_EXPERIMENTAL ENTT_NO_ETO)
# Как на устройстве: без исключений и RTTI.
target_compile_options(voxelrpg PRIVATE -fno-exceptions -fno-rtti
    -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
target_link_libraries(voxelrpg PRIVATE SDL3::SDL3-static "${VULKAN_LIB}" z pthread dl)
