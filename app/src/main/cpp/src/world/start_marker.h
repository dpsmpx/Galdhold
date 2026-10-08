/**
 * @file start_marker.h
 * @brief Мир: знак начала пути у точки появления (ROADMAP, «Знак
 * начала пути»).
 *
 * Точка появления — алгоритм (world::findSpawn), а земля молчала, что
 * здесь начало пути. Знак — след того, кто прошёл раньше, а не дом
 * героя: межа — столб с факелом в 2–4 блоках от ног в сторону
 * стартовой деревни (он же показывает, куда идти); в мире без
 * стартовой деревни — полевой колодец, и он становится точкой
 * возвращения тем же правилом, что колодец деревни
 * (player::Player::noticeWell).
 *
 * Генератор ландшафта не трогается, и круговой зависимости нет: точка
 * появления выбирается как прежде, знак ставится после, вокруг неё, —
 * правкой мира при его создании (save::WorldDeltaStore), и проверка
 * точки его не видит. План — чистая функция точки, зерна, стартовой
 * деревни среза и настоящих вокселей у точки: мир с тем же зерном
 * считает его заново при каждом открытии (main.cpp, makeWorld), и
 * где полевой колодец, после загрузки известно без записи в
 * сохранение. Знак — факт мира, а не игрока: он лежит сервисом
 * реестра (ecs::Registry::service<StartMarker>), и колодцем его
 * считает любой участник.
 */
#pragma once
#include "../core/types.h"
#include "slice.h"
#include "spawn.h"
#include "terrain.h"
#include <functional>
#include <glm/glm.hpp>
#include <vector>

namespace world {

enum class StartMarkerKind : u8 { None = 0, Cairn, FieldWell };

/// Блок знака: что поставить в клетку мира и что в ней было.
struct MarkerBlock {
    i32 x = 0, y = 0, z = 0;
    u16 block = 0;
    u16 was = 0;
};

struct StartMarker {
    StartMarkerKind kind = StartMarkerKind::None;
    /// Межа — клетка нижнего блока столба; колодец — вода в середине.
    glm::ivec3 at{ 0 };
    /// Колодец: куда он возвращает — ноги на клетке у кольца, со
    /// стороны точки появления, не в воду. У межи не задано.
    glm::vec3 respawn{ 0.f };
    std::vector<MarkerBlock> blocks;
};

/// Блок мира в клетке (UNKNOWN — неизвестно).
using MarkerVoxel = std::function<u16(i32 wx, i32 wy, i32 wz)>;

/// Межа ставится в 2–4 блоках от ног (по большей из осей).
constexpr i32 CAIRN_DIST_MIN = 2;
constexpr i32 CAIRN_DIST_MAX = 4;
/// Середина полевого колодца — в 4 блоках от ног, кольцо — в 3: стоя
/// в точке появления, колодца не коснуться, к нему надо подойти.
constexpr i32 FIELD_WELL_DIST = 4;

/// Знак у точки появления `spawn` (ноги). `village` — стартовая деревня
/// среза (SliceRole::StartVillage); не встала — nullptr, и знак —
/// полевой колодец (не встал и он — межа). `voxel` — настоящие воксели
/// у точки (до знака). Знак не занимает клетку ног и соседние с ней, не
/// встаёт на постройку, дорогу, воду и растения; места нет — kind ==
/// None.
StartMarker startMarkerPlan(const TerrainGenerator& terrain, u64 worldSeed, const glm::vec3& spawn,
                            const SliceSite* village, const MarkerVoxel& voxel);

/// Точка появления и знак мира.
struct StartPoint {
    glm::vec3   spawn{ 0.f };   ///< ноги, середина клетки
    StartMarker marker;
};

/// Точка появления и знак у неё — одним путём для игры (main.cpp,
/// makeWorld), проверок и инструментов: точка — world::findSpawn по
/// настоящим вокселям (`probe`), знак — план у неё со стартовой
/// деревней среза. Мир с тем же зерном даёт тот же ответ; сторож этого
/// между платформами — tools/worldhash.
StartPoint startPointOf(const TerrainGenerator& terrain, u64 worldSeed, SpawnVoxelProbe& probe);

const char* startMarkerKindName(StartMarkerKind k);

} // namespace world
