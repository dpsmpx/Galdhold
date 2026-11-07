/**
 * @file pathfinding.h
 * @brief Навигация по воксельной сетке: поиск пути A*.
 */
#pragma once
#include "../../core/types.h"
#include "../voxel_world.h"
#include <glm/glm.hpp>
#include <vector>

namespace world::ai {

/// Проходимость вокселя для моба:
///   - текущий и верхний блок должны быть не-solid (не мешать телу)
///   - блок под ногами ДОЛЖЕН быть solid (иначе моб "падает")
/// Исключения: allowFall=true — можно падать вниз на любую высоту.
struct MoveParams {
    f32 bodyHeight   = 1.5f;
    /// Полуширина тела: сглаживание пути (smoothPath) спрямляет только
    /// там, где проходит тело этой ширины, а не точка.
    f32 bodyRadius   = 0.35f;
    bool allowFall   = true;
    bool allowWater  = true;
    bool allowJump   = true;    // прыжок через 1 блок
    i32 maxFallDepth = 24;
};

/// Проверка: может ли моб стоять в позиции (x, y, z) — координаты
/// блока, в котором находятся ступни.
///
/// Читает мир через курсор, а не через менеджер: проверки ходят по
/// соседним клеткам, то есть почти всегда по одному и тому же чанку,
/// и поиск чанка на каждый воксель здесь — основная цена.
bool isStandable(world::VoxelReader& rd,
                 i32 x, i32 y, i32 z, const MoveParams& mp);

/// Может ли моб перейти из (x,y,z) в (nx,ny,nz) — одна клетка.
/// Проверяет все необходимые условия и возвращает стоимость шага.
bool canStep(world::VoxelReader& rd,
             i32 x, i32 y, i32 z,
             i32 nx, i32 ny, i32 nz,
             const MoveParams& mp,
             f32& stepCost);

/// Свой ритм поиска пути у каждого существа (решение автора 7 ноября
/// 2026): путь ищут только в свои такты — раз в SLOTS собственных тактов
/// существа, со сдвигом по его ключу. Общего предела поисков на такт
/// нет: когда существо получит путь, зависит только от него самого, а
/// не от того, сколько других вокруг участника просили путь в тот же
/// такт; сдвиг по ключу разносит поиски по тактам, и стая, появившаяся
/// разом, не ищет путь в одном такте.
struct PathRhythm {
    static constexpr u32 SLOTS = 4;
    /// Такты существа; ~0 — ещё ни одного.
    u32 clock = ~0u;
    /// Такт существа: первый ставит сдвиг по ключу, дальше — +1.
    void tick(u64 key) { clock = clock == ~0u ? (u32)(key % SLOTS) : clock + 1u; }
    /// Свой ли это такт для поиска.
    bool slot() const { return clock != ~0u && clock % SLOTS == 0u; }
};

/// A* с 4-связной топологией + прыжки/падения.
/// Ограничение итераций — защита от фризов на больших дистанциях.
struct PathResult {
    bool ok = false;
    std::vector<glm::ivec3> waypoints;   // последовательность блоков (y-ступни)
    f32 length = 0.f;
};

PathResult findPath(world::VoxelWorld& world,
                    const glm::ivec3& startBlock,
                    const glm::ivec3& goalBlock,
                    const MoveParams& mp,
                    i32 maxIterations = 2000);

/// Упрощение пути: удаляем промежуточные точки, где есть прямая видимость.
void smoothPath(world::VoxelWorld& world,
                std::vector<glm::ivec3>& path,
                const MoveParams& mp);

} // namespace world::ai
