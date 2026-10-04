/**
 * @file worlds.h
 * @brief Полигон: тестовые миры — источники мира движка без Galdhold.
 *
 * Движок сам мира не придумывает: чанки наполняет world::WorldSource.
 * Игра даёт рельеф с реками и деревнями, полигон — три своих мира, и
 * каждый ловит своё допущение движка:
 *
 *   plaza   ровная площадка в шашку со светильниками — мир «ни о чём»,
 *           на котором видна сама отрисовка и сведение кадра;
 *   course  та же площадка с полосой препятствий у начала координат:
 *           ступени, яма, бассейн, стены из камня и стекла — всё, во
 *           что упирается физика тела;
 *   hills   холмы из шума движка с водой в низинах — мир без края, на
 *           котором проверяются подгрузка, выгрузка и вода.
 *
 * Все три — из палитры полигона (palette.h) и детерминированы: один и
 * тот же мир на каждом запуске.
 */
#pragma once
#include "core/types.h"
#include "world/world_source.h"
#include <memory>
#include <string_view>

namespace polygon {

enum class WorldKind : u8 { Plaza, Course, Hills, Count };

/// Высота пола площадки: верх плитки — FLOOR_Y - 1, стоят на FLOOR_Y.
constexpr i32 FLOOR_Y = 20;

/// Уровень воды в холмах.
constexpr i32 HILLS_SEA = 22;

const char* worldName(WorldKind k);
/// По имени: "plaza", "course", "hills"; не такое — Count.
WorldKind worldByName(std::string_view name);

std::unique_ptr<world::WorldSource> makeWorld(WorldKind kind, u64 seed);

/// Метки старта участников на площадке: красная и синяя, по краям от
/// начала координат (у course и plaza — одни и те же). Середина метки —
/// (MARK_X, 0) по X и Z.
constexpr i32 RED_MARK_X  = -3;
constexpr i32 BLUE_MARK_X =  3;

} // namespace polygon
