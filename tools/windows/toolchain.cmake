# ============================================================
# Кросс-сборка VoxelRPG под Windows (x86_64) на Linux — решение
# автора 2 октября 2026 (ROADMAP/Полноценная нативная поддержка
# Windows…, раздел 5): тот же clang, что у hostcheck и NDK, минуты
# Linux-раннера вместо двойных минут Windows (Р12).
#
# Набор: clang и lld системы поверх MinGW-w64 из пакетов Ubuntu
# (g++-mingw-w64-x86-64-posix — заголовки Windows, CRT, libstdc++,
# winpthreads). Один и тот же в CI и в облачной сессии: что проверено
# здесь, то и собирает CI. Пути к файлам от CRT не зависят — они идут
# через широкие функции Windows (core/file_io).
# ============================================================
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

set(CMAKE_C_COMPILER   clang)
set(CMAKE_CXX_COMPILER clang++)
set(CMAKE_C_COMPILER_TARGET   x86_64-w64-mingw32)
set(CMAKE_CXX_COMPILER_TARGET x86_64-w64-mingw32)
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)
set(VOXEL_DLLTOOL     x86_64-w64-mingw32-dlltool)
set(CMAKE_EXE_LINKER_FLAGS_INIT "-fuse-ld=lld")

set(CMAKE_FIND_ROOT_PATH /usr/x86_64-w64-mingw32)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
