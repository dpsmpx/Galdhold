/**
 * @file region.h
 * @brief Мир: регион — квадрат ячеек сетки построек, который живёт вместе.
 *
 * Регион (этап 4, docs/archive/audits/REGION_AUDIT.md §3) — квадрат
 * REGION_CELLS × REGION_CELLS ячеек сетки построек (супер-чанков по
 * 256 блоков) с серединой в ячейке, кратной REGION_CELLS: ячейки
 * [5i − 2, 5i + 2] по каждой оси. Его деревни связаны дорогами между
 * собой (world::regionRoads), его поселения догоняются вместе
 * (settlement::Settlements); регионы между собой независимы.
 *
 * Середина в нуле — не случайность: срез у начала пути (slice.h,
 * ячейки от −2 до 2) целиком лежит в регионе (0, 0), и дорога от
 * стартовой деревни к соседней — внутри него в любом из направлений.
 */
#pragma once
#include "../core/types.h"

namespace world {

constexpr i32 REGION_CELLS = 5;
constexpr i32 REGION_HALF  = REGION_CELLS / 2;

/// Регион ячейки по одной оси; отрицательные — с округлением вниз.
constexpr i32 regionOfCell(i32 c) {
    const i32 v = c + REGION_HALF;
    return v >= 0 ? v / REGION_CELLS : -((-v + REGION_CELLS - 1) / REGION_CELLS);
}

/// Первая ячейка региона по оси.
constexpr i32 regionFirstCell(i32 r) { return r * REGION_CELLS - REGION_HALF; }

} // namespace world
