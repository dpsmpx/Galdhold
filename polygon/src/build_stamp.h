/**
 * @file build_stamp.h
 * @brief Полигон: отпечаток сборки для журнала.
 */
#pragma once

// Заголовок пишет цель polygon_build_sha на каждую сборку — тем же
// скриптом, что у игры (app/src/main/cpp/cmake/build_sha.cmake).
// hostcheck собирает полигон и без CMake: тогда отпечатка нет.
#if defined(__has_include)
#  if __has_include("build_sha.h")
#    include "build_sha.h"
#  endif
#endif

namespace polygon {

/// Коммит, из которого собран полигон; «-грязный» — сборка поверх
/// незакоммиченных правок.
///
/// Без него таблицу замера с телефона не привязать к коду. Первая
/// таблица (30 сентября) снята развёрткой со сдвинутыми масками, и по
/// журналу следующей нельзя было сказать, стоит ли на телефоне уже
/// исправленный APK или ещё старый.
inline const char* buildStamp() {
#ifdef VOXEL_BUILD_SHA
    return VOXEL_BUILD_SHA;
#else
    return "неизвестна (собран без CMake)";
#endif
}

} // namespace polygon
