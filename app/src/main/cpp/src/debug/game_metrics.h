/**
 * @file game_metrics.h
 * @brief Окно отладки: номера замеров игры — такты симуляции, фазы
 * генерации чанка, сохранение.
 *
 * Механизм замеров — движковый (core/debug_metrics.h); здесь только
 * номера того, что знает одна игра. Начинаются с dbg::GAME_FIRST и
 * обязаны уложиться в dbg::CAPACITY.
 */
#pragma once
#include "../core/debug_metrics.h"

namespace dbg {

enum GameMetric : u32 {
    // ---- Такт симуляции (main.cpp, simTick), мс ----
    SimTickMs = GAME_FIRST,  ///< весь такт
    SimPlayerMs,             ///< команда игрока: движение, физика, его бой
    SimMobsMs,               ///< появление и ИИ мобов
    SimNpcsMs,               ///< поселения, появление и ИИ жителей
    SimHazardsMs,            ///< ловушки и тайники
    SimItemsMs,              ///< лежащие предметы: падение, подбор, печати вихря
    SimCombatMs,             ///< снаряды, попадания, статусы, огонь
    SimProgressMs,           ///< развитие и задания
    SimWorldMs,              ///< время суток, погода, сетка соседства

    // ---- Фазы генерации чанка (world/features.cpp, воркер), мс ----
    GenColumnsMs,            ///< высоты, климат и биом колонок
    GenTerrainMs,            ///< толща и поверхность по биому и крутизне
    GenCavesMs,
    GenOresMs,
    GenLiquidsMs,            ///< море и озёра в пустотах
    GenRiversMs,             ///< русла и долины по гидросети
    GenStructuresMs,         ///< постройки и деревни
    GenRoadsMs,
    GenPoolsMs,              ///< бочаги болот
    GenFloraMs,              ///< растения и деревья
    GenTreasuresMs,
    GenSinkholesMs,          ///< провалы и прополка оставшихся без земли растений
    HydroTileMs,             ///< плитка гидросети (фоновая задача), событие

    // ---- Прочее ----
    SaveMs,                  ///< сохранение мира, событие
    PlantRayMs,              ///< луч по растениям (цель добычи, «Сорвать»), за вызов

    GAME_END
};
static_assert(GAME_END <= CAPACITY, "замеры игры не помещаются в сборщик");

} // namespace dbg
