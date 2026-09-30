# ============================================================
# Полигон движка (решение Р5, docs/direction/DECISIONS.md): программа,
# собранная ТОЛЬКО из движка и своих исходников. Игровых файлов в
# сборке нет — если движку понадобится символ VoxelRPG, полигон не
# слинкуется. Собирается скриптом polygon/run.sh; hostcheck собирает
# его без SDL и гоняет автоматический режим на lavapipe.
# ============================================================
cmake_minimum_required(VERSION 3.22)
project(engine_polygon LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

get_filename_component(PROJ "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(SRC "${PROJ}/app/src/main/cpp/src")
set(TP  "${PROJ}/third_party")

# Без SDL3 — только автоматический режим (polygon --auto).
option(POLYGON_SDL "Окно SDL3; OFF — только автоматический режим" ON)

if(POLYGON_SDL)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON  CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    add_subdirectory("${TP}/SDL" "${CMAKE_BINARY_DIR}/SDL" EXCLUDE_FROM_ALL)
endif()

find_library(VULKAN_LIB NAMES vulkan libvulkan.so.1 REQUIRED)

# ---- Движок: тот же список, что у APK и VoxelRPG на компьютере ----
set(CPP "${PROJ}/app/src/main/cpp")
include("${CPP}/cmake/engine_sources.cmake")
if(POLYGON_SDL)
    set(ENGINE_SOURCES ${VOXEL_ENGINE_SOURCES} ${VOXEL_ENGINE_SDL_SOURCES})
else()
    set(ENGINE_SOURCES ${VOXEL_ENGINE_SOURCES})
endif()
list(TRANSFORM ENGINE_SOURCES PREPEND "${CPP}/")

set(WARNINGS -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)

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

# ---- Полигон: только свои исходники ----
file(GLOB POLYGON_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
add_executable(polygon ${POLYGON_SOURCES})
target_link_libraries(polygon PRIVATE voxel_engine)
target_compile_options(polygon PRIVATE ${WARNINGS})
