/**
 * @file bench.h
 * @brief Полигон: замеры движка на хосте (--bench) и длинная сессия (--soak).
 */
#pragma once
#include "core/types.h"

namespace polygon {

/// Замеры горячих участков кадра движка; filter — подстрока названия.
int runBench(const char* filter);

/// Длинная сессия движка: мир вокруг двух участников, выгрузка, правки,
/// сохранения. Код выхода: 0 — замечаний нет.
int runSoak(int argc, char** argv);

} // namespace polygon
